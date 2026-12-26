# Troubleshooting

To see Zapper's messages, start it from a terminal: `flatpak run net.shadoworks.Zapper`.

**The screen still dims.** Check that Settings > Keep Screen On is on. The same screen shows which
methods are active while a channel plays. They stop when playback stops.

**The controller does nothing.** In Game Mode, check that the game's Steam Input layout is a gamepad
one, not keyboard and mouse. The terminal output says "Controller connected" when one is found.

**A channel won't play.** Zapper retries by itself, then shows an error; A tries again. If other
channels work, the server is probably sending nothing for that one. Settings > Stream Format switches
between MPEG-TS and HLS.

**A playlist is refused.** "There is no M3U playlist at that address" usually means the server answered with
a web page, such as a sign-in. Open the address in a browser: it should download a file starting with
`#EXTM3U`. Playlists with films only have no live channels to show.

**No HDHomeRun is found.** It must be on the same network, not a guest network or behind a VPN. If its web
page opens in a browser, type the same address under Settings > Add an HDHomeRun. A firewall can
block the search but not the typed address.

**The picture is broken or stutters.** Turn off Settings > Hardware Decoding. The options panel (Menu
while watching) shows the resolution, codec and decoder in use. On the Steam Frame, software decoding
is what testing showed.

**The guide is empty.** Use Settings > Refresh Channels and Guide. If your server has a separate guide
address, enter it under Change Server or Login.

**Start over.** Settings > Sign Out, or `flatpak uninstall --delete-data net.shadoworks.Zapper`, which
also removes the app.
