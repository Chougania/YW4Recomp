# Native Yo-Kai World Online client

## Implemented prototype

The game overlay's **Online** page now has a separate Yo-Kai World Online control. It asks for the website username and password, masks the password field, calls the account login API on a background host thread, opens an authenticated WebSocket, and shows the connection state, player count and connected usernames. The client clears the password field after submission, keeps the bearer token in memory, and requests logout when the connection ends.

The native client source is `runtime/src/ywo_client.c/.h`; `recomp/build.py` already compiles every `runtime/src/*.c` file and the runtime already links the platform socket library.

## Security boundary: local prototype only

**This transport is intentionally limited to `127.0.0.1:8080`.** It uses plain HTTP and WebSocket because the development server currently listens on loopback without TLS. It must not be pointed at a public or remote server. Remote play requires certificate-verified HTTPS/WSS (for example via WinHTTP on Windows and a supported TLS/WebSocket library on Linux) before changing this restriction.

## Test

1. Build and run the MMO server from `mmo-server` with `cargo run`.
2. Create an account on `http://127.0.0.1:8080/` (the site requires a password of at least 12 characters).
3. Build the game from the repository root using the normal YW4 Recomp build steps.
4. Open the in-game overlay, choose **Online**, scroll to **Yo-Kai World Online**, choose **Connect**, and enter the same username and password.
5. Start a second game process and connect a different account (each account currently represents one player). The roster should update as clients join and leave.

## Current limitations

- The client uses a loopback-only prototype transport; TLS and remote-server support are not implemented.
- Presence and join/leave events are synchronized. The server accepts movement messages, and the native client exposes `ywo_client_move(x, y, z)`, but the actual game-player transform has not yet been hooked up to this function.
- Remote 3D player models, animation, collision, avatar selection and actual in-world rendering are not implemented yet; the current UI reports the connected player count.
- The server currently assigns every client to `sakura_ordinary_street`; zone/area mapping from the game's current scene remains to be implemented.
- Ark Swap, Blasters, LDN and Relay are kept separate and are not changed by this client.
