# Yo-Kai World Online — architecture notes

## Separation from existing online play

The game's existing Ark Swap and Blasters multiplayer uses the Switch local-network API emulation (`nn::ldn`) and the TCP/UDP relay. Keep that implementation intact. The MMO backend is a separate protocol and service.

## Prototype topology

- HTTP: account registration and login.
- SQLite: local account, session and avatar records.
- WebSocket: authenticated presence and movement events.
- Server process: authoritative owner of the connected-player presence list.

## Avatar representation

The initial database schema reserves two avatar modes:

- `custom_player`: an original player avatar; appearance is JSON.
- `game_character`: a game character selected by a validated game-specific identifier.

The current prototype creates a default `custom_player` row. Avatar editing and character-ID validation are not implemented yet.

## Planned milestones

1. Local two-client presence test.
2. Identify the actual game scene, player transform, entity creation and rendering paths before touching the native runtime.
3. Add a dedicated native MMO client, separate from `runtime/src/ldn.c` and `runtime/src/relay.c`.
4. Add zone membership and area-of-interest filtering.
5. Add parties and cooperative battles using each player's own Yo-kai team.
6. Add server-authoritative daily quests and shared world objectives.
7. Harden remote hosting: TLS, rate limits, PostgreSQL, monitoring and backups.

## Trust boundary

The prototype only synchronizes coordinates and presence. It does not award items, validate captures or accept client-declared battle victories. Persistent progression must be validated by the server in later milestones.

## Limitations

This is not yet integrated with the game's C runtime. The test zone is hard-coded and all connected clients share a single broadcast channel. Movement is not checked against the game's collision geometry. Do not expose this prototype to the public internet.
