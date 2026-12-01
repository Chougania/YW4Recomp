# Yo-Kai World Online — MMO server prototype

This is an independent Rust backend prototype for the shared-world MMO layer. It deliberately does not replace or modify the existing LDN/relay implementation used by Ark Swap and Blasters.

## Current scope

- Account registration and login (username + password).
- Argon2 password hashing.
- Random bearer sessions; only token hashes are stored.
- SQLite database for local development.
- Authenticated WebSocket endpoint.
- Basic player presence and position broadcast in a test zone.
- Avatar data model with `custom_player` and `game_character` kinds.

This is a backend prototype only. It is not yet connected to the game's C runtime and does not implement battles, captures, quests, inventory, or rewards.

## Requirements

- Rust stable (edition 2021).

## Run locally

From this directory:

```bash
cp .env.example .env
cargo run
```

On PowerShell:

```powershell
Copy-Item .env.example .env
cargo run
```

The server listens on `127.0.0.1:8080` by default. Keep it local; this prototype is not hardened for public deployment.

Health check:

```bash
curl http://127.0.0.1:8080/health
```

## Register

```bash
curl -X POST http://127.0.0.1:8080/api/v1/auth/register \
  -H "Content-Type: application/json" \
  -d '{"username":"Joueur01","password":"un-mot-de-passe-long"}'
```

The response contains a bearer token. Treat it as a password; do not share or commit it.

## WebSocket protocol

Connect to:

`ws://127.0.0.1:8080/api/v1/world/ws`

with the HTTP header:

`Authorization: Bearer YOUR_TOKEN`

Client messages:

```json
{"type":"ping"}
{"type":"move","x":12.5,"y":0.0,"z":-4.25}
```

Server messages include `welcome`, `player_joined`, `player_moved`, `player_left`, and `pong`.

## Next integration steps

1. Inspect the game's real scene/entity and transform APIs before writing any runtime hook.
2. Add a native MMO client separately from `runtime/src/ldn.c` and `runtime/src/relay.c`.
3. Map game zones and implement area-of-interest filtering.
4. Add party state and cooperative battle sessions.
5. Add authoritative quest/world-event progression.
6. Harden deployment (TLS, rate limits, PostgreSQL, monitoring, backups).

Every player must provide their own legally obtained game files; this server contains no Yo-kai Watch assets.
