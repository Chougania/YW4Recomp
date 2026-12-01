# Yo-Kai World Online — account portal and MMO server

The mmo-server/ directory contains the account portal and the first independent MMO backend prototype. It is separate from the existing Ark Swap / Blasters LDN relay.

## What is implemented

### Website
- French responsive player portal served by Axum at /.
- Account registration and login.
- Player profile with account ID and creation date.
- Logout and server health indicator.
- The website and API share the same origin.

### Account API
- POST /api/v1/auth/register — creates an account and returns a bearer session.
- POST /api/v1/auth/login — checks the username and password.
- GET /api/v1/auth/me — returns the authenticated player's profile.
- POST /api/v1/auth/logout — revokes the current bearer session.
- Passwords are hashed with Argon2.
- Random session tokens are returned once; only SHA-256 token hashes are stored.
- SQLite database for local development.

### MMO prototype
- Authenticated WebSocket endpoint: /api/v1/world/ws.
- Basic player presence and position broadcast in a test zone.
- Avatar data model with custom_player and game_character kinds.

## Run locally

Requirements: Rust stable (edition 2021).

From the mmo-server directory:

~~~bash
cp .env.example .env
cargo run
~~~

PowerShell:

~~~powershell
Copy-Item .env.example .env
cargo run
~~~

Open the website at http://127.0.0.1:8080/

Health check: http://127.0.0.1:8080/health

The server listens on 127.0.0.1:8080 by default. Keep it local: this prototype is not hardened for public deployment.

## Create an account with curl

~~~bash
curl -X POST http://127.0.0.1:8080/api/v1/auth/register \
  -H "Content-Type: application/json" \
  -d '{"username":"Joueur01","password":"un-mot-de-passe-long"}'
~~~

The response contains a bearer token. Treat it as a password; do not share or commit it.

## WebSocket protocol

Connect to ws://127.0.0.1:8080/api/v1/world/ws with the HTTP header Authorization: Bearer YOUR_TOKEN.

Client messages:

~~~json
{"type":"ping"}
{"type":"move","x":12.5,"y":0.0,"z":-4.25}
~~~

Server messages include welcome, player_joined, player_moved, player_left, and pong.

## Game integration status

The game already has an Online page in its in-game overlay, but it currently controls the existing relay-based online features and player display name. The new website/account API is not yet wired into the native game login screen. That requires a dedicated HTTPS client and a separate MMO login control in the existing Online page. This is intentionally kept separate from runtime/src/ldn.c and runtime/src/relay.c so Ark Swap and Blasters remain untouched.

See docs/GAME_CLIENT_INTEGRATION.md for the next native-client step and API contract.

## Before public hosting

- Put Axum behind HTTPS (reverse proxy with valid TLS).
- Add per-IP and per-account rate limits to registration and login.
- Add email verification, password reset and account recovery before real public use.
- Configure backups and monitoring.
- Move to PostgreSQL before a larger player population.
- Add zone-based broadcast filtering and server-authoritative game state.

Every player must provide their own legally obtained game files; this server contains no Yo-kai Watch assets.
