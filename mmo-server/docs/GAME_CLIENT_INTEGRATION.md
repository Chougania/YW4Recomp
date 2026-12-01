# Native game login and MMO client integration

## Current state

The website and Rust API provide account creation, login, bearer sessions and an authenticated WebSocket. The server currently keeps a prototype presence in one test zone (`sakura_ordinary_street`) and relays player join, movement and leave events only to connections in that zone.

**The native game client is not implemented yet.** The runtime must not be described as MMO-connected until the native transport and in-game UI have been built and tested.

## Player flow

1. The player creates an account on the website.
2. In the game's separate Yo-Kai World Online page, the player enters the same username and password.
3. The native client sends `POST /api/v1/auth/login` with JSON `{"username":"...","password":"..."}`.
4. It keeps the returned bearer token in memory only (never save the password or token to the game save).
5. It opens `wss://<server>/api/v1/world/ws` with `Authorization: Bearer <token>`.
6. The server sends `welcome` with the player's id, username, zone id and the existing players in that zone.
7. The client sends movement updates as JSON `{"type":"move","x":1.0,"y":0.0,"z":2.0}`. It handles `player_joined`, `player_moved`, `player_left`, `pong` and `error`.
8. On logout, send `POST /api/v1/auth/logout` with the same bearer token and close the WebSocket.

## WebSocket protocol

Client messages:
- `{"type":"ping"}`
- `{"type":"move","x":0.0,"y":0.0,"z":0.0}`

Server messages:
- `{"type":"welcome","player_id":"...","username":"...","zone_id":"...","players":[...]}`
- `{"type":"player_joined","player":{...}}`
- `{"type":"player_moved","player":{...}}`
- `{"type":"player_left","player_id":"..."}`
- `{"type":"pong"}`
- `{"type":"error","message":"..." }`

Coordinates are prototype host-world coordinates, not yet converted from the game's actual world coordinate system. The server currently accepts finite values in the range [-10000, 10000].

## Runtime integration constraints

- The Online page in `runtime/src/gamemenu.c` currently belongs to the existing LDN/relay, Ark Swap, Blasters and Discord features. Add a distinct MMO section; do not repurpose those controls.
- Do not modify `runtime/src/ldn.c` or `runtime/src/relay.c`.
- Runtime sources are compiled from `runtime/src/*.c` by `recomp/build.py`.
- The runtime has host socket emulation for the guest's LDN sockets, not a general HTTPS/TLS HTTP client.
- A supported TLS + HTTP + WebSocket transport must be integrated for both Windows and Linux, including certificate verification and build/link/runtime library deployment. Plain HTTP or an unverified TLS connection is not acceptable for a remote server.
- Network work must run off the game/render thread. Pass results to the UI through a thread-safe state object.
- Passwords must be cleared immediately after login; tokens must be held only in memory and revoked on logout.
- Do not log credentials, bearer tokens or full authorization headers.

## Remaining implementation and verification

1. Select and pin a cross-platform TLS/HTTP/WebSocket dependency and wire its Windows/Linux build and runtime deployment into `recomp/build.py`.
2. Add a dedicated native module (for example `runtime/src/ywo_client.c/.h`) with a worker thread, login/logout, WebSocket receive loop and bounded message queue.
3. Add a separate Yo-Kai World Online page to the game menu with username/password prompts, connection status and player list.
4. Convert the game's actual player transform into the server's world-coordinate format and apply remote player transforms on the game thread.
5. Test two game processes in the same zone, disconnect/reconnect, invalid credentials, network loss and token revocation on Windows and Linux.

Until these steps are completed and tested, the MMO works only in the server prototype and not from inside the game.
