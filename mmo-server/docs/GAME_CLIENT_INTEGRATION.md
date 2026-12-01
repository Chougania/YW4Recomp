# Native game login — implementation notes

The in-game overlay is in runtime/src/gamemenu.c. Its existing Online page already has a profile section, but it belongs to the original LDN/relay feature set. MMO identity must be added as a separate section.

## Required user experience

- No registration form in the game.
- Login asks for the website username and password.
- On success, show the authenticated username and an MMO-connected status.
- On failure, show a short readable error without logging credentials.
- Logout revokes the session and disconnects the MMO WebSocket.

## API

- POST /api/v1/auth/login with JSON {"username":"...","password":"..."}.
- Read token from the JSON response.
- Connect to wss://<server>/api/v1/world/ws with Authorization: Bearer <token>.
- POST /api/v1/auth/logout with the same bearer token.

## Why this change is separate

The current runtime build compiles all runtime/src/*.c files through recomp/build.py. A native HTTPS dependency has to be resolved for both Windows and Linux and linked by that build script. The runtime has host socket emulation for the guest's LDN sockets, but it does not currently provide a general-purpose TLS HTTP client.

The web portal and API are ready for this client, but the native in-game login is not yet implemented. Do not use plaintext HTTP against a remote server and do not modify runtime/src/ldn.c or runtime/src/relay.c for this feature.
