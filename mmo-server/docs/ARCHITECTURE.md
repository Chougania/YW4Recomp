# Yo-Kai World Online — architecture

## Account and website flow

The player portal is served by the same Axum process and origin as the API:

1. A player registers on the website with a username and password.
2. The API hashes the password with Argon2 and creates an account.
3. The API returns a random bearer token. The website keeps it in tab-scoped session storage.
4. The player later enters the same username and password in the native game's MMO login UI.
5. The native client exchanges credentials for a bearer token using POST /api/v1/auth/login.
6. The token authenticates the MMO WebSocket connection.

The game must never implement account registration. It should only offer login, logout, and a connection status.

## API contract

### Login

POST /api/v1/auth/login

Request:

~~~json
{"username":"Joueur01","password":"a-long-password"}
~~~

Response:

~~~json
{
  "account_id":"uuid",
  "username":"Joueur01",
  "token":"ywo_...",
  "expires_in_seconds":2592000
}
~~~

The token is a secret. Keep it in memory where possible, never write it to logs, and clear it on logout.

### Profile

GET /api/v1/auth/me

Header: Authorization: Bearer <token>

### Logout

POST /api/v1/auth/logout

Header: Authorization: Bearer <token>

### MMO WebSocket

GET /api/v1/world/ws

Header: Authorization: Bearer <token>

The initial protocol synchronizes player presence and positions only.

## Game runtime integration

The current native overlay already has an Online page in runtime/src/gamemenu.c. It is currently responsible for the original relay server selection, Ark Swap / Blasters room settings and the local player display name. Those controls must remain unchanged.

The MMO login should be a distinct card/control on that page with:
- Account username input.
- Password input (masked).
- Connect / disconnect action.
- Connection state and authenticated username.
- A separate MMO server URL setting, not the LDN relay address.

Implementation requirements before wiring it into the runtime:
- Add a dedicated ywo_auth.c/.h module, not code inside ldn.c or relay.c.
- Use HTTPS with certificate validation for remote servers.
- Perform network requests off the window/game thread.
- Do not persist the password. Store a session token only if the user opts in; otherwise keep it in memory.
- Use the bearer token for the WebSocket handshake.
- Clear the token and close the MMO socket on logout.
- Do not trust game-client movement, battle, capture or reward claims as authoritative.

The runtime build currently compiles its C sources directly from runtime/src/*.c; its build/dependency resolver must be extended deliberately for the chosen cross-platform HTTPS library before adding the native client. Do not silently fall back to plaintext HTTP for public servers.

## Separation from existing online play

The game's existing Ark Swap and Blasters multiplayer uses the Switch local-network API emulation (nn::ldn) and the TCP/UDP relay. Keep that implementation intact. The MMO backend is a separate protocol and service.

## Prototype topology

- HTTP: account registration, login, profile and logout.
- SQLite: local account, session and avatar records.
- WebSocket: authenticated presence and movement events.
- Server process: authoritative owner of the connected-player presence list.

## Trust boundary and limitations

The prototype only synchronizes coordinates and presence. It does not award items, validate captures or accept client-declared battle victories. Persistent progression must be validated by the server in later milestones.

This is not yet a production service. Do not expose it directly to the public internet.
