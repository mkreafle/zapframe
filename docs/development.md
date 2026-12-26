# Development

Zapper is C++20 and Qt 6 Quick. libmpv draws the video, SDL 3 reads controllers.

## Layout

| Path | What it does |
|---|---|
| `src/backend` | Account, channels, guide, favourites and preferences, exposed to QML |
| `src/xtream`, `src/m3u`, `src/hdhr`, `src/epg` | Xtream Codes, M3U, HDHomeRun and XMLTV parsing, without I/O |
| `src/tunerfinder` | Searches the network for HDHomeRun tuners |
| `src/player` | mpv, reconnecting, stall detection |
| `src/keepawake` | Holds off dimming and sleep |
| `src/headset` | Notices when a Steam Frame is taken off |
| `src/gamepad` | Turns controller input into key events |
| `qml/` | The interface; colours and sizes are in `Theme.qml` |
| `tests/` | Unit tests, also run by the Flatpak build |
| `art/` | Steam library artwork and the script that draws it |

## Things worth knowing

- **Dimming in Game Mode.** Steam ignores the usual inhibitors there. It watches gamescope's
  `GAMESCOPE_INPUT_COUNTER` root window property, which only key events raise. Zapper taps F24 through
  XTEST, which is why the Flatpak asks for full X11 access.
- **HDHomeRun.** Found by a UDP broadcast on port 65001. The key for the guide service (`DeviceAuth`)
  changes, so it is read from the tuner before every guide download; never log it. When a channel fails,
  the reason is in the stream's `X-HDHomeRun-Error` header.
- **Steam Frame decoder.** `/dev/video-dec0`, reached through FFmpeg's `v4l2m2m`. mpv's `auto-safe` never
  tries it, so `src/player.cpp` names it when the device is accessible. It fails to start if the picture
  size is unknown when it opens, hence the longer stream analysis there; any failure falls back to
  software. The device is not in the default permissions because that needs `--device=all`.
- **Playlists are untrusted.** mpv can open local files and devices by address, so `src/m3u.cpp` only lets
  streaming schemes through. Channel ids are a hash of the guide id and name, because addresses change.
- **moc.** Raw strings that hold web addresses make it skip the test class. Use `json()` in the tests.
- **Controllers in Game Mode.** SDL hides Steam's virtual controller unless
  `SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD=1`. Zapper sets it.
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
| `ZAPPER_TEST_PAD` | A file of SDL button names, one per line, with `wait <ms>` for pauses. `righty+` or `righty-` pushes an axis; a number after a name holds it that many ms |
| `ZAPPER_DEBUG` | Any value: print mpv's verbose log. It can contain stream addresses, which include your login |
| `ZAPPER_TEST_SENSOR` | A file holding a proximity reading, used in place of the headset's sensor. Also turns on the Steam Frame's one-handed controls |
