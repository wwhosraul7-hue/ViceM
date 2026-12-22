# The VI:MP in-game interface

Code: `client/ui.h` (included by `vimp.cpp`; turns players into simple views) and `client/ui_kit.h` (the drawing:
colours, typeface and shapes of the identity, see `docs/IDENTITY.md`). ViceHook only draws rectangles, text in Segoe
UI, and images, so `ui_kit.h` draws each string in Barlow Condensed into a texture.

## What it shows

- **Name tags** over each remote player: a dark plate with a slanted edge, the name, a health bar (green, amber,
  red), and below it the state and the distance. States: `down` (name and edge in red), `shooting`, `aiming` and
  `armed` (orange edge), `driving` and `passenger`. Tags shrink with distance, fade past 60 % of `tag_range`, and
  are not drawn beyond it.
- **Connection badge**, bottom left: the VI:MP logo, a dot that is green (connected), pulsing amber (connecting) or
  red (no answer or refused), the server, your name, and the ping in colour.
- **Player list**, top right: yourself first, then every player in the server, up to 12 rows. The players in your
  range come first, nearest first, each with a state dot, the name (clipped when long), the state, a health bar and
  the distance; the rest of the server follows by name as `far`, fainter and with no health or distance (their game
  is out of range, so yours knows only their name). The header counts them: `8 online · 3 near`. F3 shows and hides
  it. The server sends the whole list (`KIND_PLAYERS`, [PROTOCOL.md](PROTOCOL.md)); with an older server the list has
  the players in range only, as before.
- **Notices**, top left: "Connected to", "Lost the connection to the server", "The server refused the connection",
  and the ones of `/car` and weapon drops. They also go to `vimp.log` as `ui: ...`. Players coming into range or
  going out of it get none (until 2026-12-12 they did, "X is near" and "X left", and a player 300 m away seemed to
  have left the server); the chat's server lines say who joins and who leaves.
- **Chat**, bottom left above the badge: the last 7 lines for 14 s each, the server's own lines (joins, leaves) in
  italics. T opens the entry line, Enter sends, Esc closes; while it is open the game gets no keyboard. Lines are
  typed with the game window's keyboard layout, accents with dead keys included (´ then a gives á). What players type
  is drawn in ViceHook's own Segoe UI, not as textures: every texture stays until the game closes, and a chat would
  run out of them. Each line also goes to `vimp.log` as `chat: ...`.
  Each line sits on a plate with an edge in the sender's colour, long
  lines wrap, `/me` lines read "* Name waves", and the answers of our commands carry a small tag (HELP, TP, POS).
  The entry line is a text field: Left/Right, Home/End, Ctrl for whole words, Shift to select, Ctrl+A, Ctrl+C/X/V
  with Windows' clipboard (also Ctrl+Insert, Shift+Insert, Shift+Delete), Up/Down for the lines sent before, Tab to
  complete a command (again: the next one that fits). While it is open: 12 lines with their times, PgUp/PgDn scroll
  back through the last 200, Ctrl+Up/Down pick one and Ctrl+C copies it. A line that starts with `/` shows the
  commands that fit, ours in aqua and the server's in orange. Notices only your game sees (a seat taken, `/ents`)
  carry a tag like our commands' answers. The chat's font is loaded as you join, not in the frame of the first line.
- **Chat commands** (client/chatcmd.h): `/help [command]`, `/clear`, `/me <action>`, `/players`, `/id`, `/pos`
  (also copied to the clipboard), `/time [hh[:mm] | day | night]` (only in your game), `/kill`, `/ping`, `/fps` (again: a counter, top centre).
  A server lists the commands it answers in its info.json (`"vimpChat"`: /passive, /pvp, /team, the admin ones and
  the resources' RegisterCommand); those go to it, even with the name of one of ours, and `/help` lists them. A
  command neither we nor the server have stays here with a note. An older
  server lists nothing: every command we do not run goes to it, as before.
- **Settings menu**, in the middle (`menu_key`, F2: Esc is the game's own menu): the debug panel, name tags and their
  distance, the player list, notices, the text chat, the interface size, and the voice chat (on or off, push to talk
  or open microphone, volume, microphone gain; on a server where no resource uses voice the row says so). Up and down choose a row, left and right or Enter change it, Esc or F2
  close it; a pad's D-pad, A and B work too. While it is open the game gets no keyboard. A change shows at once and is
  written to `vimp.ini` (code: `client/settings.h`). Tab goes through its pages: **Servers**, Settings, Debug ·
  Tests. Servers lists your saved servers and the public ones, with players and ping (read from `vimp.exe servers
  --public --tsv`); Enter twice on one has `vimp.exe` start the game again on it. A game opened without a server (from
  the layer's own launcher) is offline: the badge says "Offline · F2 servers" and the menu opens on Servers by itself
  once the world is up (`client/lobby.h`).

`vimp.ini` is watched while playing: when another program changes one of the menu's keys (the launcher's Settings,
whose *In game* section has the same rows, or an editor), the game applies it within a second and says so in a notice.
A `VIMP_*` variable still wins at start, but a later change to the file is applied.

A full health bar is the highest health seen (ours or anyone's), because a character's maximum cannot be read
without a native that is not tested yet.

## Options (`vimp.ini` or `VIMP_*`)

Chat, the player list, the name tags and the player blips have no switch here: the server's resources decide
them for everyone (`docs/RESOURCES.md`, "The server decides").

The game's keys and the chat's line counts are in the launcher's Settings (*In game* and *Keys*) and in the F2 menu
(group Keys), which apply a change at once; `console_key` and `big_map_key` are read when the game starts. Every
`*_key` takes the same names (`keyByName`, client/vimp.cpp): a letter or a digit, F1 to F24, `Enter`, `UP` `DOWN`
`LEFT` `RIGHT`, `CAPSLOCK`, `LALT`; `none` where a key may be left out (the scoreboard, the minimap, the big map,
the weapon, passenger and point keys). A key set by hand that the launcher does not list stays a choice there.

| Key | Default | What it does |
|---|---|---|
| `tag_range` | 150 | metres up to which tags show |
| `players_key` | F3 | key for the list (F4 to F10 belong to larp and ViceHook; F11 is the debug panel) |
| `ui_scale` | 1 | everything bigger or smaller (0.5 to 3) |
| `chat_key` | Enter | the key that opens the chat (Enter: the main one or the keypad's) |
| `voice_key` | N | push to talk |
| `scoreboard_key` | F4 | held to show the scoreboard |
| `map_key` | DOWN | brings the game's minimap up for a few seconds |
| `console_key`, `big_map_key` | F8, none | the F8 console (docs/CONSOLE.md) and the game's big map; read at start |
| `weapon_pickup_key`, `weapon_drop_key`, `passenger_key`, `point_key` | E, none, G, B | pick up and drop weapons, get in as a passenger, point |
| `chat_lines` | 7 | lines shown while not typing (1 to 30) |
| `chat_lines_typing` | 12 | lines shown while typing (1 to 40) |
| `disable_phone` | 1 | 1: `phone_action` is disabled every frame and the game never sees `phone_key`, so the phone does not open (F2: Game phone off). 2: also puts the phone away if it comes out anyway; untested. 0: off |
| `phone_key` | T | Keys kept from the game, comma separated (letters, digits, F1-F24, UP DOWN LEFT RIGHT; `none`). Under larp T is the pad's d-pad up (controls.ini `dpad_up = UP, T`). The chat still gets them |
| `phone_action` | INPUT_PHONE | The control action disabled: VI's controls are the joaat of V's names (INPUT_PHONE = 0x4CF871D0, seen by `controls`). A name, `0x<hash>`, a number, or -1 for none |
| `menu_key` | F2 | the key that opens the settings menu |
| `debug` | 0 | the debug panel (`debug_key`, F11, shows and hides it) |
| `dev` | 0 | 1: the test bench (`mirror`, `probe`, `record`, `autotest`, `observe`, `vista`, `top_cam`, `jump_mode=test`); without it those keys are ignored |

## Trying it without the game

`build\client\Release\ui_preview.exe <background.jpg> <out.png>` draws every part with sample players over an image;
scene 4 (`ui_preview <in> <out> 1920 1080 4`) draws the settings menu, scenes 15 and 16 the connection-lost box (counting
down, then disconnected), scenes 17 to 20 the F8 console (as it opens, with a filter, with a line picked, with an object open).
Scene 21 shows the full-width status below the download bar. Scenes 22 and 23 show a refused connection,
first with just the reason and then with a long message and session history. Refusals omit the progress bar
and resource count. The reason wraps to five lines before truncation.
With `VIMP_PREVIEW_THEME=<theme.json>` it draws them in a player's theme (a `theme` resource), as the game would: the
pictures of the official themes on resources.vimp.app are made this way.
`vimp-bot --names Lucia,Mateo,Sofia --showcase` puts three bots on a server to look at in game: one loses health and
goes down for 4 s out of every 30, one has a pistol and aims half the time, and one is healthy.

## Still to do

- Chat: FiveM's `chat` resource and its `chatMessage` event; `/weather` (SET_WEATHER_TYPE takes arguments not yet
  known in this game, and VI's weather names are unknown); the mouse to select lines.
- Tags show through walls: there is no visibility test.
