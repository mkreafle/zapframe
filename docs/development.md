# Development

Zapframe is C++20 and Qt 6 Quick. libmpv draws the video, SDL 3 reads controllers.

## Layout

| Path | What it does |
|---|---|
| `src/backend` | Account, channels, guide, favourites and preferences, exposed to QML |
| `src/xtream`, `src/m3u`, `src/hdhr`, `src/epg` | Xtream Codes, M3U, HDHomeRun and XMLTV parsing, without I/O |
| `src/tunerfinder` | Searches the network for HDHomeRun tuners |
| `src/session` | One connection to a channel, shared by watching and recording |
| `src/feed`, `src/tape` | Fetch a live channel into a buffer that can be paused and rewound |
| `src/storage`, `src/httpfile` | Files on this device, on SMB shares and on the recorder |
| `src/recorder`, `src/library` | Schedule, recording, and the folders and descriptions for media servers |
| `src/adbreaks` | Finds commercial breaks |
| `src/convert` | Puts recordings into MP4 or MKV without encoding them again |
| `src/server` | [Zapframe Recorder](recorder.md), the stand-alone program in the container |
| `src/remote` | Talks to it from Zapframe |
| `src/player` | mpv, reconnecting, stall detection |
| `src/keepawake` | Holds off dimming and sleep |
| `src/headset` | Notices when a Steam Frame is taken off |
| `src/discord` | Shows what is on in Discord, over its local socket |
| `src/desktop` | Windows and monitors on a normal desktop |
| `src/gamepad` | Turns controller input into key events |
| `docker/` | The recorder's container and Unraid template |
| `firetv/` | The TV app: separate Android code, with [its own notes](../firetv/README.md) |
| `qml/` | The interface; colours and sizes are in `Theme.qml` |
| `tests/` | Unit tests, also run by the Flatpak build |
| `art/` | Steam library artwork and the script that draws it |

## Things worth knowing

- **Dimming in Game Mode.** Steam ignores the usual inhibitors there. It watches gamescope's
  `GAMESCOPE_INPUT_COUNTER` root window property, which only key events raise. Zapframe taps F24 through
  XTEST, which is why the Flatpak asks for full X11 access.
- **HDHomeRun.** Found by a UDP broadcast on port 65001. The key for the guide service (`DeviceAuth`)
  changes, so it is read from the tuner before every guide download; never log it. When a channel fails,
  the reason is in the stream's `X-HDHomeRun-Error` header.
- **Steam Frame decoder.** `/dev/video-dec0`, reached through FFmpeg's `v4l2m2m`. mpv's `auto-safe` never
  tries it, so `src/player.cpp` names it when the device is accessible. It fails to start if the picture
  size is unknown when it opens, and waits for ever, with Zapframe, when it gets much from before the first key frame. So live
  channels begin at one (`Tape::nextKey`), and so do recordings; any failure falls back to
  software. The device is not in the default permissions because that needs `--device=all`.
- **Playlists are untrusted.** mpv can open local files and devices by address, so `src/m3u.cpp` only lets
  streaming schemes through. Channel ids are a hash of the guide id and name, because addresses change.
- **Button labels.** QML names buttons as on the Deck and looks them up in `gamepad.glyphs`. Steam's virtual
  controller claims to be an Xbox one, so anything from Valve keeps the Deck's labels unless Steam's
  `virtualgamepadinfo.txt` names another controller. The Flatpak may read that one file.
- **One connection per channel.** Many logins allow only one, and a tuner serves one. Anything that needs a channel asks for its `Session`
  and never opens the address itself.
- **Slow shares.** Closing a large file on a network share can take over 20 seconds. All file work happens off the main thread, and a
  recording goes to this device while its share is away.
- **Recorder.** Devices hold a random token and the recorder only its hash. A pairing code works once. A device only changes to the recorder's other
  address after `/zapframe` there gave the same id, so that a stranger's network never gets the token. `/`, `/zapframe` and `/pair` are
  the only addresses that answer without a token. It must never log stream addresses, which contain the login.
- **Conversion.** `convert` uses the same clock as `adbreaks`, so the marks fit both files. The new file is checked and named in the
  plan before the old one is deleted, so there is a whole one wherever it is interrupted. The recorder's video addresses end in the kind of
  file, so that a player never goes on in a different file. `tests/convert.cpp` tries it on any file.
- **Commercials.** A break needs black and silence at its edges; a missing channel logo in between confirms it. Black bars
  are removed first, because their edges look like a logo.
- **Discord.** Only names, times and descriptions go out. Never add the guide's logos,
  posters or links: they can contain the server's address. The only picture is Zapframe's own icon, from this repository.
  Test with a stand-in socket, because anything sent to the real one is seen by your friends.
- **Desktop extras.** `desktop.active` is false in Game Mode and on the Frame. Check it before adding
  anything for the mouse, so the controller interface stays the same.
- **Changing monitor.** Wayland only takes one along with a full screen request, and Qt only passes it on for
  a hidden window, so `src/desktop.cpp` hides the window first. Playback carries on.
- **Clicks.** `TapHandler` lets a tap through to whatever is underneath. Put a `MouseArea` at the bottom of
  anything that floats over something clickable.
- **moc.** Raw strings that hold web addresses make it skip the test class. Use `json()` in the tests.
- **Controllers in Game Mode.** SDL hides Steam's virtual controller unless
  `SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD=1`. Zapframe sets it.
- **Reconnecting.** A dropped or stalled channel is retried up to 8 times. After the second retry it
  alternates between MPEG-TS and HLS.
- **Headset sensor.** Only read on ARM SteamOS. It reads 0.7 to 1.4 off the face and 5.6 to 73 on
  it; `in_proximity_nearlevel` is on another scale. If it can't be read, or hasn't seen anyone since the
  start, the headset counts as worn. So does any button press. While it is off, `Player.away`
  drops the stream but remembers the channel.
- **ARM builds under qemu.** CMake's `file(GLOB)` can come back empty for Qt6Gui. `CMakeLists.txt` has a
  guard for it.
- **One-handed controls.** The Frame's two controllers arrive as one gamepad. The right one has the right
  stick, A, B, X, Y, Menu, R1 and R2, so on a Frame everything must be reachable from those.
- **QML names.** Don't call a property `onSomething`: QML takes it for a signal handler.

## Testing and debugging

| Variable | Value |
|---|---|
| `ZAPFRAME_TEST_PAD_ID` | Vendor and product the test controller claims, such as `054c:0ce6` for a PS5 one |
| `ZAPFRAME_TEST_PAD` | A file of SDL button names, one per line, with `wait <ms>` for pauses. `righty+` or `righty-` pushes an axis; a number after a name holds it that many ms |
| `ZAPFRAME_DEBUG` | Any value: print mpv's verbose log. It can contain stream addresses, which include your login |
| `ZAPFRAME_TEST_SENSOR` | A file holding a proximity reading, used in place of the headset's sensor. Also turns on the Steam Frame's one-handed controls |
