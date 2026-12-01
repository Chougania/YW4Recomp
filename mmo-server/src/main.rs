use argon2::{password_hash::{PasswordHash, PasswordHasher, PasswordVerifier, SaltString}, Argon2};
use axum::{
    extract::{ws::{Message, WebSocket, WebSocketUpgrade}, State},
    http::{header::AUTHORIZATION, HeaderMap, StatusCode},
    response::{IntoResponse, Response},
    routing::{get, post},
    Json, Router,
};
use rand::{rngs::OsRng, RngCore};
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use sqlx::{sqlite::{SqliteConnectOptions, SqlitePoolOptions}, SqlitePool};
use std::{collections::HashMap, env, net::SocketAddr, str::FromStr, sync::Arc, time::{SystemTime, UNIX_EPOCH}};
use tokio::sync::{broadcast, RwLock};
use tower_http::{services::ServeDir, trace::TraceLayer};
use tracing::{error, info};
use uuid::Uuid;

const SESSION_SECONDS: i64 = 30 * 24 * 60 * 60;
const TEST_ZONE: &str = "sakura_ordinary_street";

#[derive(Clone)]
struct AppState {
    db: SqlitePool,
    events: broadcast::Sender<WorldEvent>,
    players: Arc<RwLock<HashMap<String, PlayerPresence>>>,
}

#[derive(Clone)]
struct WorldEvent {
    zone_id: String,
    message: String,
}

#[derive(Clone, Serialize)]
struct PlayerPresence {
    player_id: String,
    username: String,
    zone_id: String,
    x: f32, y: f32, z: f32,
}

#[derive(Deserialize)]
struct Credentials { username: String, password: String }

#[derive(Serialize)]
struct AuthResponse {
    account_id: String,
    username: String,
    token: String,
    expires_in_seconds: i64,
}

#[derive(Serialize)]
struct ApiError { error: String }

#[derive(Deserialize)]
#[serde(tag = "type", rename_all = "snake_case")]
enum ClientMessage { Ping, Move { x: f32, y: f32, z: f32 } }

#[derive(Serialize)]
#[serde(tag = "type", rename_all = "snake_case")]
enum ServerMessage {
    Welcome { player_id: String, username: String, zone_id: String, players: Vec<PlayerPresence> },
    PlayerJoined { player: PlayerPresence },
    PlayerMoved { player: PlayerPresence },
    PlayerLeft { player_id: String },
    Pong,
    Error { message: String },
}

#[tokio::main]
async fn main() {
    dotenvy::dotenv().ok();
    tracing_subscriber::fmt()
        .with_env_filter(env::var("RUST_LOG").unwrap_or_else(|_| "info,tower_http=info".into()))
        .init();

    let host = env::var("HOST").unwrap_or_else(|_| "127.0.0.1".into());
    let port: u16 = env::var("PORT").unwrap_or_else(|_| "8080".into()).parse().expect("Invalid PORT");
    let database_url = env::var("DATABASE_URL").unwrap_or_else(|_| "sqlite://yo_kai_world.db".into());
    let options = SqliteConnectOptions::from_str(&database_url)
        .expect("Invalid DATABASE_URL").create_if_missing(true).foreign_keys(true);
    let db = SqlitePoolOptions::new().max_connections(5).connect_with(options).await
        .expect("Could not connect to SQLite");
    initialize_database(&db).await.expect("Database initialization failed");

    let (events, _) = broadcast::channel::<WorldEvent>(1024);
    let state = AppState { db, events, players: Arc::new(RwLock::new(HashMap::new())) };
    let app = Router::new()
        .route("/health", get(health))
        .route("/api/v1/auth/register", post(register))
        .route("/api/v1/auth/login", post(login))
        .route("/api/v1/auth/me", get(me))
        .route("/api/v1/auth/logout", post(logout))
        .route("/api/v1/world/ws", get(world_ws))
        .fallback_service(ServeDir::new("web").append_index_html_on_directories(true))
        .layer(TraceLayer::new_for_http())
        .with_state(state);

    let address: SocketAddr = format!("{host}:{port}").parse().expect("Invalid HOST/PORT");
    let listener = tokio::net::TcpListener::bind(address).await.expect("Could not bind server");
    info!("Yo-Kai World Online listening on http://{address}");
    axum::serve(listener, app).await.expect("HTTP server failed");
}

async fn initialize_database(db: &SqlitePool) -> Result<(), sqlx::Error> {
    sqlx::query("CREATE TABLE IF NOT EXISTS accounts (
        id TEXT PRIMARY KEY, username TEXT NOT NULL UNIQUE COLLATE NOCASE,
        password_hash TEXT NOT NULL, created_at INTEGER NOT NULL DEFAULT (unixepoch()))")
        .execute(db).await?;
    sqlx::query("CREATE TABLE IF NOT EXISTS sessions (
        token_hash TEXT PRIMARY KEY, account_id TEXT NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
        expires_at INTEGER NOT NULL)")
        .execute(db).await?;
    sqlx::query("CREATE TABLE IF NOT EXISTS avatars (
        account_id TEXT PRIMARY KEY REFERENCES accounts(id) ON DELETE CASCADE,
        avatar_kind TEXT NOT NULL DEFAULT 'custom_player'
          CHECK (avatar_kind IN ('custom_player', 'game_character')),
        game_character_id TEXT, appearance_json TEXT NOT NULL DEFAULT '{}')")
        .execute(db).await?;
    Ok(())
}

async fn health() -> impl IntoResponse {
    Json(serde_json::json!({"status":"ok","service":"yo-kai-world-online","version":"0.2.0"}))
}

async fn register(State(state): State<AppState>, Json(body): Json<Credentials>)
    -> Result<impl IntoResponse, (StatusCode, Json<ApiError>)> {
    let username = body.username.trim();
    validate_credentials(username, &body.password)?;
    let salt = SaltString::generate(&mut OsRng);
    let hash = Argon2::default().hash_password(body.password.as_bytes(), &salt)
        .map_err(|_| api_error(StatusCode::INTERNAL_SERVER_ERROR, "Password hashing failed."))?.to_string();
    let account_id = Uuid::new_v4().to_string();
    if let Err(err) = sqlx::query("INSERT INTO accounts (id, username, password_hash) VALUES (?, ?, ?)")
        .bind(&account_id).bind(username).bind(hash).execute(&state.db).await {
        if err.to_string().to_lowercase().contains("unique") {
            return Err(api_error(StatusCode::CONFLICT, "Username already exists."));
        }
        error!("Account insert failed: {err}");
        return Err(api_error(StatusCode::INTERNAL_SERVER_ERROR, "Database operation failed."));
    }
    sqlx::query("INSERT INTO avatars (account_id) VALUES (?)").bind(&account_id)
        .execute(&state.db).await
        .map_err(|_| api_error(StatusCode::INTERNAL_SERVER_ERROR, "Avatar creation failed."))?;
    let token = create_session(&state.db, &account_id).await
        .map_err(|_| api_error(StatusCode::INTERNAL_SERVER_ERROR, "Session creation failed."))?;
    Ok((StatusCode::CREATED, Json(AuthResponse {
        account_id, username: username.into(), token, expires_in_seconds: SESSION_SECONDS
    })))
}

fn validate_credentials(username: &str, password: &str)
    -> Result<(), (StatusCode, Json<ApiError>)> {
    if !(3..=24).contains(&username.chars().count())
        || !username.chars().all(|c| c.is_ascii_alphanumeric() || c == '_' || c == '-') {
        return Err(api_error(StatusCode::BAD_REQUEST,
            "Username must be 3-24 characters (letters, numbers, _ or -)."));
    }
    if !(12..=128).contains(&password.len()) {
        return Err(api_error(StatusCode::BAD_REQUEST, "Password must contain 12-128 bytes."));
    }
    Ok(())
}

async fn login(State(state): State<AppState>, Json(body): Json<Credentials>)
    -> Result<impl IntoResponse, (StatusCode, Json<ApiError>)> {
    let row = sqlx::query_as::<_, (String, String, String)>(
        "SELECT id, username, password_hash FROM accounts WHERE username = ? COLLATE NOCASE")
        .bind(body.username.trim()).fetch_optional(&state.db).await
        .map_err(|_| api_error(StatusCode::INTERNAL_SERVER_ERROR, "Database operation failed."))?;
    let Some((account_id, username, stored_hash)) = row else {
        return Err(api_error(StatusCode::UNAUTHORIZED, "Invalid username or password."));
    };
    let parsed = PasswordHash::new(&stored_hash)
        .map_err(|_| api_error(StatusCode::INTERNAL_SERVER_ERROR, "Stored password hash is invalid."))?;
    if Argon2::default().verify_password(body.password.as_bytes(), &parsed).is_err() {
        return Err(api_error(StatusCode::UNAUTHORIZED, "Invalid username or password."));
    }
    let token = create_session(&state.db, &account_id).await
        .map_err(|_| api_error(StatusCode::INTERNAL_SERVER_ERROR, "Session creation failed."))?;
    Ok(Json(AuthResponse { account_id, username, token, expires_in_seconds: SESSION_SECONDS }))
}

async fn me(State(state): State<AppState>, headers: HeaderMap)
    -> Result<impl IntoResponse, (StatusCode, Json<ApiError>)> {
    let (account_id, username) = authenticate(&headers, &state.db).await
        .ok_or_else(|| api_error(StatusCode::UNAUTHORIZED, "Please sign in again."))?;
    let created_at: i64 = sqlx::query_scalar("SELECT created_at FROM accounts WHERE id = ?")
        .bind(&account_id).fetch_one(&state.db).await
        .map_err(|_| api_error(StatusCode::INTERNAL_SERVER_ERROR, "Database operation failed."))?;
    Ok(Json(serde_json::json!({
        "account_id": account_id, "username": username, "created_at": created_at
    })))
}

async fn logout(State(state): State<AppState>, headers: HeaderMap) -> StatusCode {
    let Some(token) = bearer_token(&headers) else { return StatusCode::NO_CONTENT; };
    let hash = hex::encode(Sha256::digest(token.as_bytes()));
    let _ = sqlx::query("DELETE FROM sessions WHERE token_hash = ?").bind(hash).execute(&state.db).await;
    StatusCode::NO_CONTENT
}

async fn create_session(db: &SqlitePool, account_id: &str) -> Result<String, sqlx::Error> {
    let mut random = [0u8; 32];
    OsRng.fill_bytes(&mut random);
    let token = format!("ywo_{}", hex::encode(random));
    let hash = hex::encode(Sha256::digest(token.as_bytes()));
    sqlx::query("INSERT INTO sessions (token_hash, account_id, expires_at) VALUES (?, ?, ?)")
        .bind(hash).bind(account_id).bind(unix_now() + SESSION_SECONDS).execute(db).await?;
    Ok(token)
}

fn bearer_token(headers: &HeaderMap) -> Option<&str> {
    headers.get(AUTHORIZATION)?.to_str().ok()?.strip_prefix("Bearer ")
}

async fn authenticate(headers: &HeaderMap, db: &SqlitePool) -> Option<(String, String)> {
    let token = bearer_token(headers)?;
    let hash = hex::encode(Sha256::digest(token.as_bytes()));
    sqlx::query_as::<_, (String, String)>(
        "SELECT accounts.id, accounts.username FROM sessions
         JOIN accounts ON accounts.id = sessions.account_id
         WHERE sessions.token_hash = ? AND sessions.expires_at > ?")
        .bind(hash).bind(unix_now()).fetch_optional(db).await.ok().flatten()
}

async fn world_ws(ws: WebSocketUpgrade, State(state): State<AppState>, headers: HeaderMap)
    -> Result<Response, StatusCode> {
    let (account_id, username) = authenticate(&headers, &state.db).await.ok_or(StatusCode::UNAUTHORIZED)?;
    Ok(ws.on_upgrade(move |socket| handle_socket(socket, state, account_id, username)))
}

async fn handle_socket(mut socket: WebSocket, state: AppState, account_id: String, username: String) {
    let player_id = account_id.clone();
    let zone_id = TEST_ZONE.to_string();
    let mut receiver = state.events.subscribe();
    let snapshot = {
        let players = state.players.read().await;
        players.values().filter(|p| p.zone_id == zone_id).cloned().collect::<Vec<_>>()
    };
    let presence = PlayerPresence {
        player_id: player_id.clone(), username: username.clone(), zone_id: zone_id.clone(),
        x: 0.0, y: 0.0, z: 0.0
    };
    state.players.write().await.insert(player_id.clone(), presence.clone());
    let welcome = ServerMessage::Welcome { player_id: player_id.clone(), username, zone_id: zone_id.clone(), players: snapshot };
    if send_message(&mut socket, &welcome).await.is_err() {
        state.players.write().await.remove(&player_id);
        return;
    }
    broadcast(&state, &zone_id, &ServerMessage::PlayerJoined { player: presence });

    loop {
        tokio::select! {
            incoming = socket.recv() => match incoming {
                Some(Ok(Message::Text(text))) => match serde_json::from_str::<ClientMessage>(&text) {
                    Ok(ClientMessage::Ping) => {
                        if send_message(&mut socket, &ServerMessage::Pong).await.is_err() { break; }
                    }
                    Ok(ClientMessage::Move { x, y, z }) => {
                        if !x.is_finite() || !y.is_finite() || !z.is_finite()
                            || x.abs() > 10000.0 || y.abs() > 10000.0 || z.abs() > 10000.0 {
                            let err = ServerMessage::Error { message: "Coordinates outside prototype limits.".into() };
                            let _ = send_message(&mut socket, &err).await;
                            continue;
                        }
                        let changed = {
                            let mut players = state.players.write().await;
                            if let Some(p) = players.get_mut(&player_id) {
                                p.x=x; p.y=y; p.z=z; Some(p.clone())
                            } else { None }
                        };
                        if let Some(player) = changed { broadcast(&state, &zone_id, &ServerMessage::PlayerMoved { player }); }
                    }
                    Err(_) => {
                        let err = ServerMessage::Error { message: "Invalid JSON message.".into() };
                        let _ = send_message(&mut socket, &err).await;
                    }
                },
                Some(Ok(Message::Close(_))) | None => break,
                Some(Err(_)) => break,
                _ => {}
            },
            event = receiver.recv() => match event {
                Ok(event) if event.zone_id == zone_id => {
                    if socket.send(Message::Text(event.message.into())).await.is_err() { break; }
                },
                Ok(_) => {},
                Err(broadcast::error::RecvError::Lagged(_)) => continue,
                Err(broadcast::error::RecvError::Closed) => break,
            }
        }
    }
    state.players.write().await.remove(&player_id);
    broadcast(&state, &zone_id, &ServerMessage::PlayerLeft { player_id });
}

async fn send_message(socket: &mut WebSocket, message: &ServerMessage) -> Result<(), axum::Error> {
    let json = serde_json::to_string(message).expect("Server message serialization");
    socket.send(Message::Text(json.into())).await
}

fn broadcast(state: &AppState, zone_id: &str, message: &ServerMessage) {
    if let Ok(json) = serde_json::to_string(message) {
        let _ = state.events.send(WorldEvent { zone_id: zone_id.to_string(), message: json });
    }
}

fn api_error(status: StatusCode, message: &str) -> (StatusCode, Json<ApiError>) {
    (status, Json(ApiError { error: message.into() }))
}

fn unix_now() -> i64 {
    SystemTime::now().duration_since(UNIX_EPOCH).unwrap_or_default().as_secs() as i64
}
