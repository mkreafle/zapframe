# Zapper for Fire TV

Live TV from an Xtream Codes server, an M3U playlist or an HDHomeRun, on Fire TV sticks with Fire OS 6 or newer.
A native Android app with the look of [Zapper for Linux](../README.md). It does not run on Vega OS, which the newest
sticks have: look under **Settings > My Fire TV > About**.

## Install

Download `zapper-firetv.apk` from the [latest release](https://github.com/mkreafle/zapper/releases/latest).

1. On the stick, open **Settings > My Fire TV > About**, highlight the stick's name and press Select seven times.
2. In **My Fire TV > Developer Options**, turn on **ADB Debugging**. The address is under **About > Network**.
3. On a computer with [adb](https://developer.android.com/tools/releases/platform-tools), and accepting the question on the TV:

       adb connect <the stick's address>
       adb install -r zapper-firetv.apk

Turn ADB Debugging off again afterwards. Newer versions install the same way and keep your login and favourites.

An HDHomeRun on your network is found by itself. Add an IPTV server or a playlist in **Settings**.

## Remote

| | Watching | Channels | Guide |
|---|---|---|---|
| Select | Channel info | Watch; on a later programme, reminder on or off | Watch channel; on a later programme, reminder on or off |
| Up / Down | Change channel | Move | Move |
| Left | Channel list | Menu on the left | Earlier |
| Right | Options | | Later |
| Back | Channel list | Back to TV | Back to TV |
| Menu | Options | Settings | Now |
| Rewind / Fast forward | Last channel / Guide | Previous / next group | 2 hours back / on |
| Play/Pause | Favourite | Favourite | Favourite |

Search, reminders, the sleep timer and hidden channels work as described in the [main guide](../README.md#search-reminders-sleep-timer-and-hidden-channels).
Reminders appear while Zapper is open.

## Building

Needs Podman and the Android SDK (platform 37.2) in `~/Android/Sdk`.

    podman build -t zapper-android .
    ./build.sh assembleRelease testDebugUnitTest

The app ends up in `app/build/outputs/apk/release/`. The signing key is read from `~/zapper-tv-key` (`zapper-tv.jks` and a
`password` file), outside the project; without one, the release is left unsigned. Keep a backup of the key: updates only
install over the app when they are signed with the same one.

Debug builds take a login from adb (`am start … --es server … --es user … --es pass … --es source iptv`) and share the
release's key, so a release can be installed over them and keeps the login. Release builds ignore this.

## Notes for changes

- `Model`, `Epg`, `Reminders` and `Sources` are plain Kotlin and covered by `CoreTest`; `Store` loads and remembers, `Tv` plays, `Ui` draws every screen.
- Leaving the app must free the tuner. The player's listeners are removed before it is released, because a slow release reports an error that would otherwise reconnect.
- Never log or show addresses: they contain the login.
- Android doesn't follow redirects between http and https by itself.

## License

GPL-3.0-or-later, like the rest of Zapper. Uses AndroidX Media3 (Apache 2.0) and
[Jellyfin's build of its FFmpeg decoder](https://github.com/jellyfin/jellyfin-androidx-media) (GPL 3) for Dolby sound.
The font is Google Sans Flex (OFL) and the icons are Material Symbols (Apache 2.0).
