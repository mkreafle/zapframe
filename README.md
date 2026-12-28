# Zapframe

A live TV (IPTV) client for Steam Deck, Steam Frame and any Linux desktop, packaged as a Flatpak.
It plays from Xtream Codes servers, including Dispatcharr, from M3U playlists, and from HDHomeRun tuners
on your network. You can pause and rewind live TV, and record it. Everything works from a controller.
The screen stays on while you watch, including in SteamOS Game Mode.

![Channel list](docs/images/channels.png)

| Guide | Options |
|---|---|
| ![Guide](docs/images/guide.png) | ![Options](docs/images/options.png) |

Zapframe is only a player. It comes with no channels: you need a server login, a playlist or an HDHomeRun of your own.

## Why the new name?

This app was called Zapper until version 1.6. [Francis Lavoie's zapper](https://github.com/francislavoie/zapper), a live TV player
and recording service, had the name first, so we changed ours. The two projects are separate and share a name only by coincidence. If you want
movies and shows, catch-up or Tvheadend, take a look at theirs.

Updating keeps your settings. The hidden app ID is still `net.shadoworks.Zapper`, so that the update finds the app you have.

## Install

Download the file for your device from the [latest release](https://github.com/mkreafle/zapframe/releases/latest):

| Device | File |
|---|---|
| Steam Deck, PCs | `zapframe-x86_64.flatpak` |
| Steam Frame, other 64-bit ARM | `zapframe-aarch64.flatpak` |
| Fire TV, Google TV, Android TV | `zapframe-firetv.apk`, see [On a TV](#on-a-tv) |
| A server, such as Unraid | [Zapframe Recorder](docs/recorder.md), to record while your devices are off |

Then, in a terminal in the download folder (Desktop Mode on SteamOS):

    flatpak install --user ./zapframe-x86_64.flatpak

The first install also downloads the KDE runtime from Flathub if you don't have it. To update, install
the newer file the same way; your login and favourites are kept.

**Game Mode:** in Desktop Mode, right-click Zapframe in the application menu and choose **Add to Steam**.
Artwork for the library entry is in [art/](art/).

**First start:** enter the server address, username and password. The guide address is optional; when it
is empty, Zapframe asks the server for its guide.

## On a TV

There is an app for Fire TV sticks with Fire OS 6 or newer, worked entirely with the remote. It is made to run on Google TV and
Android TV too, such as Chromecast and NVIDIA Shield, but hasn't been tried on a real one yet. It is
`zapframe-firetv.apk` in the [latest release](https://github.com/mkreafle/zapframe/releases/latest).
How to install it and what the buttons do is in [firetv/README.md](firetv/README.md).

## M3U playlists

Choose **M3U Playlist** on the sign-in screen, or **Add an M3U Playlist** in Settings, and enter its
address. Long ones are easier to paste with Ctrl+V in Desktop Mode. If the playlist names a guide, Zapframe
uses it; otherwise you can enter the address of an XMLTV guide. Channels are matched to the guide by id,
then by name.

- Films and series in the list are skipped.
- Only web and network streams are accepted, not files on the device. The list itself needs a web address
  too.
- One playlist at a time. If your provider offers an Xtream login as well, prefer that: it is less to type.

## HDHomeRun

Zapframe looks for a tuner on your network when it starts and remembers it. If the search finds nothing,
choose **Add an HDHomeRun** in Settings and type its address. Without an IPTV login, choose
**HDHomeRun** on the sign-in screen.

With more than one source set up, the first button above the channel list switches between them. Each
keeps its own favourites and recent channels.

- Copy-protected channels are left out, as only SiliconDust's own apps can play them.
- The guide comes from SiliconDust's online service, which Zapframe asks using the tuner's own key. How many
  days it covers depends on what they provide for your tuner.
- Every channel being watched takes one tuner. When all are busy, Zapframe says so.
- If you have several, Zapframe uses the first one that answers, or the one whose address you type.

## Pause and rewind live TV

Press A while watching to open the time bar. Then:

| Controller | Keyboard | |
|---|---|---|
| A | Enter, or Space at any time | Pause and play |
| Left / right | Arrows | 30 seconds back or on |
| L2 (R2 on a Steam Frame) | Home | Back to live |
| B | Esc | Close the bar and carry on playing |

`,` and `.` also jump 30 seconds, without opening the bar first. You can go back as far as Zapframe has kept the channel, which begins when you
switch to it and is dropped when you leave it. **Settings > Rewind Space** says where it is kept:

- **Memory:** about 10 to 25 minutes in HD. Nothing is written to a drive.
- **This Device:** longer, up to the limit you choose. An hour of HD takes about 2 to 8 GB.
- **Network:** the same on an SMB share, such as one on a NAS. If it can't be reached, memory is used.

## Recording

Choose a programme in the guide, or open the options while watching: **Record**, **Record Every Episode** or **Record New
Episodes**. The **Recordings** page in the side bar has what is recorded and scheduled, and your series. You can play a recording while it is still
running. There are two ways to record:

- **This device** records while Zapframe is open and the device is awake. Recordings go to `Videos/Zapframe`, or to an SMB share if you choose
  **Network** under **Settings > Recordings Folder**. If the share goes away, they wait on the device until it is back.
- **[Zapframe Recorder](docs/recorder.md)** runs on a server and records whether your devices are on or not. All paired devices
  share its schedule and recordings. Once you add it, it does all the recording. It works
  [away from home with Tailscale](docs/recorder.md#away-from-home-with-tailscale) too.

Recordings are sorted into `Movies` and `Shows` folders with descriptions and pictures, so Jellyfin, Plex and Kodi can use them
as they are. Commercial breaks are looked for afterwards and marked in files next to the video, which isn't changed itself. If you like, finished recordings
become MP4 files (Settings > Convert Recordings). See
[the recorder's guide](docs/recorder.md#files) for the files.

**Settings > Record Longer** starts earlier and ends later than the guide says, for programmes that overrun.

Record only what you may. The rules for copying television differ between countries and providers.

## Search, reminders, sleep timer and hidden channels

- **Search**, the last button above the channel list, looks through channel names and the whole guide, by title and
  episode. What is on now comes first; selecting it tunes in.
- **Reminders:** select a later programme in the guide or in the search results, and again to remove it. Half a minute
  before the start Zapframe asks whether you want to switch to it, also when it is on another source. This only works
  while Zapframe is open. The **Reminders** button above the channel list shows what you have set.
- **Sleep timer:** in the options while watching. It stops the TV after 15 minutes to 2 hours or at the end of the
  programme, and asks a minute before.
- **Settings > Hide Channels** leaves channels out of the lists, the guide and the search. With a keyboard, H hides the
  selected channel in the list.

## Controls

| Controller | Keyboard | Watching TV | In the menu |
|---|---|---|---|
| D-pad / left stick | Arrows | Up/down change channel, left opens the list, right opens options | Move |
| A | Enter | [Pause and rewind](#pause-and-rewind-live-tv), retry a failed channel | Select |
| B | Esc | Open the channel list | Back to TV |
| X | F | Favourite | Favourite |
| Y | G | Guide | Guide |
| L1 / R1 | [ / ] | Change channel | Previous / next group; two hours in the guide |
| L2 | Home | Last channel | Top of the list; now in the guide |
| Menu | S (menu), O (TV) | Options: record, audio, subtitles, picture, sleep timer | Settings |

The hints on screen show the buttons of the controller you used last: Steam Deck, Xbox, PlayStation or
Switch. On a Switch controller the buttons go by their letters, so A selects.

On a **Steam Frame** the right controller is enough on its own: its stick moves and changes channel, and
R2 does what L2 does above. R1 steps through the groups and comes round to the first again. The left
controller still works too.

To quit, go left to the side bar and choose **Quit**, below Settings. Going up from Channels gets there too.

`/` searches, F11 toggles full screen, Ctrl+Q quits.

### On a desktop

Everything can be clicked, including the hints along the bottom. These extras don't appear in SteamOS Game
Mode or on a Steam Frame, which have their own volume and screen controls.

| | |
|---|---|
| **Move the mouse** | Shows the bar with the volume and full screen buttons; it and the pointer hide again |
| **Wheel** | Volume over the picture, scrolling in lists |
| **Double-click the picture** or F11 | Full screen or window |
| **Right-click** | On the picture, opens the channel list; on a channel, makes it a favourite |
| **+ / - / M** | Volume and mute |

To choose a monitor for full screen, use **Settings > Monitor**, which appears when there are several. The
volume, the monitor, the window's size and whether it was full screen are kept for next time.

## Discord

**Settings > Show on Discord** tells your Discord friends that you are watching. It is off until you turn
it on, and has two levels: **Zapframe Only** shows that you are watching, **Channel** also shows the channel,
the programme with its episode, and its description when someone points at the icon. Your server's address,
your login and the channel logos are never sent.

It needs the Discord app on the same device; Discord in a web browser won't do. If Discord is started after
Zapframe it can take 20 seconds to connect.

## Keeping the screen on

While a channel plays, Zapframe holds off dimming and sleep in three ways:

1. `org.freedesktop.ScreenSaver`, or the Inhibit portal, for desktops.
2. A logind idle inhibitor.
3. In SteamOS Game Mode, a tap of the unused F24 key every 20 seconds. Steam runs its own idle timer
   there, reset by gamescope's `GAMESCOPE_INPUT_COUNTER`. Only key events move that counter, not
   pointer motion.

All three stop when playback stops. On a Steam Frame, playback stops once the headset has been off for
10 seconds, so it goes quiet and can sleep. Put it back on and the channel returns, live.

When no picture is moving, the screen goes black with a dim, drifting clock to prevent burn-in: after a
minute on a channel that doesn't respond, or three minutes in the menu. The first press only wakes it. A
menu left open over a playing channel closes after five minutes.

 Settings > Keep Screen On turns them off and shows which are active.

## Build

    ./build.sh            # this machine's architecture
    ./build.sh aarch64    # needs qemu-user-static on an x86 machine; slow

Needs `org.flatpak.Builder` from Flathub. The bundle lands in `dist/`. See
[docs/development.md](docs/development.md) for the code layout and testing, and
[docs/troubleshooting.md](docs/troubleshooting.md) if something doesn't work.

## Notes

- Your login, and that of a network share, is stored unencrypted in the app's sandbox folder, readable only by your user.
- Live channels only: no films, series or catch-up from the server.

## Licence

GPL-3.0-or-later. Uses mpv, libplacebo, libass, SDL and Qt. The font is Google Sans Flex (OFL) and the
icons are Material Symbols (Apache 2.0); see `licenses/`. The look follows Azahar VR's menu.
