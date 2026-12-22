# Voice chat

VI:MP itself has no voice chat. It only **carries** voice, as FiveM does: `vimp.asi` captures the microphone, sends it
in 20 ms Opus frames over the game's UDP connection, the server passes each frame on to the right players, and the
client plays it. What players get (proximity voice, radio, phone calls, the HUD) is up to a **resource**, through the
FiveM Mumble natives ([CLIENT-API.md](CLIENT-API.md#voice-chat-mumble-compatible-opus)).

- The default one is **`voice`** in [VI-MP/server-data](https://github.com/VI-MP/server-data) (`ensure voice`):
  proximity voice for every player, and a small HUD (push-to-talk key, TALKING, who hears you, who talks).
- pma-voice and other FiveM voice resources work the same way, instead of it or beside it.

## No voice resource, no microphone

The microphone opens only while a client script of the server drives voice (calls a Mumble native such as
`MumbleSetTalkerProximity` or `MumbleSetVoiceTarget`). A server with no voice resource gets no voice from anybody; the F2
menu's *Voice chat* row says that no resource on this server uses voice chat (the player's settings stay for the next).
`stop voice` in the server console closes every microphone within a second; `ensure voice` opens them again unless the player chose listen-only (output only) or turned voice off.

## The `voice` resource

`resources/voice/client.lua`, Lua like any other resource: copy it, change it, or replace it.

| Convar | Default | What it does |
|---|---|---|
| `voice_range` | `15` | Metres a player is heard at (1 to 100). `setr voice_range 25` in `server.cfg` |

The HUD sits bottom right. While you are quiet it shows your push-to-talk key; while you talk, **TALKING** and what the
server says became of your voice (`VOICE_ACK`, four times a second): HEARD BY 2 PLAYERS, NOBODY IN RANGE HEARS YOU,
THE SERVER MUTED YOU, NO REPLY FROM THE SERVER, or THE MICROPHONE HEARS NOTHING. Above it, the players talking now.
It draws with VI:MP's resource drawing natives (`DrawVimpText`, `DrawVimpRect`).

A resource reads that state with `GetVimpVoiceState()` (client): `nil` while the microphone is off, else a table with
`talking`, `mode` (`ptt`, `open`, or `listen`), `key`, `micLevel` (0..1), `monitor`, `muted`, `ackAgo` (seconds since the server's
last reply, `-1` never), `heardBy` and `serverMuted`.

### Updating a server from before

Voice was built in until VI:MP 0.3.3-beta.10. A `server.cfg` from then has no `ensure voice`, so after updating its
players would have no voice: add `ensure voice`, and copy `resources/voice` from server-data (or the release zip's
`server\resources`) if your resources folder lacks it. VI:MP's window does it once by itself for the `server\server.cfg`
it hosts (the Host server screen, the installer's example server): it adds the line unless the file already names
`voice` (even as `#ensure voice`, which is how you keep it off) or a supported alternative such as `pma-voice`.
It checks nested `exec` configs too, and leaves everything unchanged if an include cannot be read or is outside
the hosted config directory. In that case, add the resource yourself only if your server still needs it.

## The player's settings

These are the player's own, in the F2 menu and the launcher's Settings. `voice=0` keeps this player's microphone and
speakers off on every server; it cannot turn voice on where no resource uses it.

| `vimp.ini` key | Default | What it does |
|---|---|---|
| `voice` | `1` | `0` turns voice off: no microphone, no speakers |
| `voice_key` | `N` | Push-to-talk key: a letter, `F1`..`F12`, `CAPSLOCK`, `LALT`, or a virtual-key number |
| `voice_mode` | `ptt` | `ptt`: push to talk; `open`: transmit on voice activity; `listen`: open speakers only, never the microphone |
| `voice_vad` | `0.02` | Loudness that opens the microphone in `open` mode (RMS, 0..1) |
| `voice_volume`, `mic_gain` | `1` | Volume of others' voices, and of your own microphone |
| `voice_input_device` | empty | The microphone: a Windows endpoint id. Empty follows Windows' default |
| `voice_output_device` | empty | The speakers or headphones, the same way |

### Personal mute

In F8, use `players` to find a server player ID, then `voicemute 7` or `voiceunmute 7`.
This discards that speaker's buffered and incoming voice on **your client only**. It applies to proximity,
radio and named targets. Other listeners, server routing, moderation and the sender's delivery counts do not
change. The mute survives a distance cull and a voice-resource restart. It clears when the roster reports
the player leaving or being replaced, or when you reconnect; it is not an account block list. Servers without
the full roster cannot bind a new mute safely.

**Three-client check (Windows):** With A/B/C in proximity, B mutes A: C should still hear A, and B should
still hear C. Repeat on a shared radio channel out of proximity. Unmute on B and verify A is audible.
Reconnect B; repeat with B muted locally by C and reuse B's ID after leaving. In F2 choose *Listen only*
on B, hold PTT and try open-mic or resource PTT while B stays in listen-only mode: no outgoing frames,
no input device opened (check log and Windows mic indicator with other capture apps closed), but A and C
remain audible. Restart the voice resource and switch output devices; neither should open the microphone.
Switch back to PTT and speak. Compare `voice=0`: neither capture nor playback.

### Settings (F2, and the launcher)

The F2 menu's *Microphone and speakers* rows:
- choose the microphone and the speakers from Windows' list (read again each time the menu opens);
- show the microphone's level live (the tick is where `open` mode starts talking);
- *Hear yourself*: your microphone in your headphones, only for you, off when the menu closes;
- *Test the speakers*: two short notes where the voices play.

Listen-only also prevents the launcher's microphone test while the mode is selected.
The launcher's Settings has the same: both lists, a level meter with *Hear yourself*, and a test sound. It writes
the same keys to `larp\mods\vimp.ini`, and a running game switches devices within a second.

The debug panel (F11) has a `voice:` line:
- whether you are talking;
- the microphone level;
- frames sent, played and made up for loss;
- whether a script or plain proximity decides who hears you;
- who is talking right now.

## How it works

- **Microphone:** the microphone (waveIn, 48 kHz mono) is encoded with Opus at 32 kbit/s in 20 ms frames, with in-band
  error correction. While you talk, each frame goes to the server as one `VOICE` datagram. See
  [PROTOCOL.md](PROTOCOL.md).
- **Routing:** the server passes a frame on as `VOICE_FROM` to:
  - every member of the frame's channels, and everyone listening to those channels, the way Mumble handles a voice
    target;
  - the players the frame names;
  - with the proximity flag, every player within `range` metres in the speaker's routing bucket
    (`SetPlayerRoutingBucket`): a player in another bucket does not see the speaker, so does not hear them either. The
    server caps the range at 100 m and checks it against its own positions. Channels and named players reach across
    buckets (a call, a radio).

  The server also caps each player at 75 frames a second. A player a server script has muted reaches no one.
- **Playback:** each speaker gets a short buffer against network jitter. Playback starts after 60 ms of voice. A lost
  frame is rebuilt from the next frame's error-correction data, or guessed by the decoder. The buffer is cut back if it
  grows past 160 ms.
- **Placement:** speakers are mixed in stereo (waveOut):
  - by distance and by side, relative to the camera;
  - a resource's volume override plays a speaker flat at that volume;
  - an audio submix plays as a band-limited radio voice.
- **Mouth:** while a player's voice arrives, their copy's mouth moves: the client gives the copy the game's facial mood
  `moodtalking` (`_SET_PLAYER_FACIAL_MOOD`), and `moodnormal` when they stop, then lets the mood go
  (`_CLEAR_PLAYER_FACIAL_MOOD`) so the game's own faces come back. It changes only when a player starts or stops
  talking. A model without that mood keeps a still mouth; a fault turns it off and logs it. Nothing on the wire: it
  follows the voice frames that arrive.

## Resources (pma-voice)

The client prelude (`server/src/prelude.lua`) keeps what scripts set through FiveM's voice natives, and hands it to
`vimp.asi` once a frame when it changes:

| Natives | Effect |
|---|---|
| `MumbleSetVoiceChannel`, `NetworkSetVoiceChannel` | The channel you are in (sent as `VOICE_STATE`) |
| `MumbleAddVoiceChannelListen`, `MumbleRemoveVoiceChannelListen` | The channels you hear |
| `MumbleSetVoiceTarget`, `MumbleAddVoiceTargetChannel`, `MumbleAddVoiceTargetPlayerByServerId` and the rest | Who your frames are for. Once a target is set, it replaces plain proximity. |
| `MumbleSetTalkerProximity` | The range sent with each frame, used for the distance falloff |
| `MumbleSetVolumeOverrideByServerId`, `MumbleSetSubmixForServerId` | Volume and radio effect for one speaker |
| `MumbleSetActive`, `NetworkSetVoiceActive` | Mute your microphone |
| `MumbleIsPlayerTalking`, `NetworkIsPlayerTalking` | True while frames from that player arrive (or while you talk) |
| `SetControlNormal(_, 249, 1.0)` | Holds push-to-talk; pma-voice's radio uses it |

## Tests

- `voice_test 127.0.0.1:7799` runs two clients against a real `vimp-server`. One talks a 440 Hz tone. The test checks
  the pitch and level the other hears in each case:
  - by channel, and on another channel (where nothing should be heard);
  - by distance, in range and out of range;
  - by name;
  - with 20 % of the datagrams lost.
- `voice_test --talk 127.0.0.1:7799 60` is a player that talks two alternating notes to everyone and reports what it
  hears. Use it to test the game against a talking player.
- `voice_test` also checks, without a server, that *Hear yourself* plays the microphone back and that the test chime
  plays and stops; and, with one, that the speaker is told how many players its voice reached.
- `voice_test` with `voice_test_tone=1` and `dev=1` in the game's `vimp.ini`: the game talks a test tone 3 s of every
  5 instead of the microphone, to see the indicator without speaking.
- `scripts_test` prints what pma-voice set: channel, listened channels, target and range.
