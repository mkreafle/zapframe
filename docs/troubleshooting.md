# Troubleshooting

To see Zapframe's messages, start it from a terminal: `flatpak run net.shadoworks.Zapper`.

**The screen still dims.** Check that Settings > Keep Screen On is on. The same screen shows which
methods are active while a channel plays. They stop when playback stops.

**The controller does nothing.** In Game Mode, check that the game's Steam Input layout is a gamepad
one, not keyboard and mouse. The terminal output says "Controller connected" when one is found.

**A channel won't play.** Zapframe retries by itself, then shows an error; A tries again. If other
channels work, the server is probably sending nothing for that one. Settings > Stream Format switches
between MPEG-TS and HLS.

**A playlist is refused.** "There is no M3U playlist at that address" usually means the server answered with
a web page, such as a sign-in. Open the address in a browser: it should download a file starting with
`#EXTM3U`. Playlists with films only have no live channels to show.

**No HDHomeRun is found.** It must be on the same network, not a guest network or behind a VPN. If its web
page opens in a browser, type the same address under Settings > Add an HDHomeRun. A firewall can
block the search but not the typed address.

**The picture is broken or stutters.** Turn off Settings > Hardware Decoding. The options panel (Menu
while watching) shows the resolution, codec and decoder in use. On the Steam Frame it is
software decoding unless you turn on the video chip as described next.

**Using the Steam Frame's video chip.** Zapframe can use it for H.264 channels, which greatly cuts the
processor time spent on decoding, but channels take about a second longer to start. Flatpak hides the chip by default, and the only permission
that shows it opens every device, **including the headset's cameras**. Zapframe doesn't use the cameras, but
the choice is yours. To allow it, close Zapframe, then run this on the Frame:

```sh
flatpak override --user --device=all net.shadoworks.Zapper
```

To undo it, which also clears any other permission changes you made for Zapframe:

```sh
flatpak override --user --reset net.shadoworks.Zapper
```

Interlaced channels and MPEG-2, which many HDHomeRun channels use, are still decoded in software because
the chip can't play them.

**A channel can't be paused.** Rewind needs a moment after the channel starts. On a TV, channels that only come as HLS can't be paused.

**Rewind doesn't use the network share.** Settings > Rewind Space says whether it is in use now. A change applies from the next channel.
If the share can't be reached or is too slow, use Memory or This Device.

**A recording is missing.** Without Zapframe Recorder, Zapframe has to be open and the device awake when the programme starts. The
Recordings page says why a recording failed. "All tuners or connections are in use" means other channels were being watched or
recorded; many IPTV logins allow only one or two at a time.

**The end of a programme is cut off.** Choose more time under Settings > Record Longer.

**Commercial marks are wrong or missing.** They are found by black and silent moments and the channel's logo, which doesn't suit every
channel. Turn them off with Settings > Mark Commercials.

**Something about the recorder** is in [its own guide](recorder.md#if-something-doesnt-work).

**Discord shows nothing.** Settings > Show on Discord says whether Zapframe is connected. In Discord, check
that sharing your activity is allowed in its settings. If Discord isn't a Flatpak, start it before Zapframe.
The Equibop Flatpak keeps its connection to itself, so it has to be opened to Zapframe, which also lets Zapframe
reach the other private runtime files of Equibop:

```sh
flatpak override --user --filesystem=xdg-run/.flatpak/org.equicord.equibop/xdg-run net.shadoworks.Zapper
```

**The guide is empty.** Use Settings > Refresh Channels and Guide. If your server has a separate guide
address, enter it under Change Server or Login.

**Start over.** Settings > Sign Out, or `flatpak uninstall --delete-data net.shadoworks.Zapper`, which
also removes the app.
