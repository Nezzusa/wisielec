# Communication Protocol

TCP, plain UTF-8 text.

Each message is one line ending with `\n`:

```
CODE|arg1|arg2|...
```

Arguments are ordered and depend on the message code. Unused arguments are simply omitted. Numbers are decimal. Max line length: 4096 bytes. Malformed line or wrong argument count closes the connection.

Nick and room name: max 255 bytes, no `|`, `;`, `:`, `\n`, `\r`.

Lists:
- player list: `id:nick;id:nick;...`
- room list: `id:status:players:name;...` (`status`: `waiting` or `in_progress`)

## Client → Server

| Message | Arguments | Meaning |
| ------- | --------- | ------- |
| `LOGIN` | `nick` | Register nick. |
| `CREATE_ROOM` | `room_name` | Create room (sender becomes leader). |
| `JOIN_ROOM` | `room_id` | Join a waiting room. |
| `LEAVE_ROOM` | — | Leave room, back to lobby. |

## Server → Client

| Message | Arguments | Meaning |
| ------- | --------- | ------- |
| `ERROR` | `error_code` | Request rejected. |
| `LOGIN_OK` | `player_id`, `max_players`, `max_errors` | Login accepted. |
| `LOBBY_SNAPSHOT` | `room_list` (optional, empty = no rooms) | Full room list, only on entering/returning to lobby. |
| `ROOM_UPDATED` | `room_id`, `room_name`, `room_status`, `player_count` | Room created/changed (to lobby players). |
| `ROOM_REMOVED` | `room_id` | Room deleted (to lobby players). |
| `ROOM_JOINED` | `room_id`, `leader_id`, `player_list` | Joined room, with current players. |
| `PLAYER_JOINED` | `player_id`, `nick` | New player in the room. |
| `PLAYER_LEFT` | `player_id`, `new_leader_id`, `reason` | Player left the room. |

`reason`: `voluntary`, `disconnect` or `timeout`.

## Errors

`NICK_TAKEN`, `ROOM_FULL`, `GAME_ALREADY_STARTED`, `ROOM_NOT_FOUND`.

## Examples

```
LOGIN|alice
LOGIN_OK|1|6|6
CREATE_ROOM|room1
ROOM_JOINED|1|1|1:alice
ROOM_UPDATED|1|room1|waiting|1
JOIN_ROOM|1
ROOM_JOINED|1|1|1:alice;2:bob
PLAYER_JOINED|2|bob
ROOM_UPDATED|1|room1|waiting|2
LOBBY_SNAPSHOT|1:waiting:2:room1
LEAVE_ROOM
PLAYER_LEFT|2|1|voluntary
ROOM_REMOVED|1
ERROR|NICK_TAKEN
```
