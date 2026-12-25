# Troubleshooting

To see Zapper's messages, start it from a terminal: `flatpak run net.shadoworks.Zapper`.

**The screen still dims.** Check that Settings > Keep Screen On is on. The same screen shows which
methods are active while a channel plays. They stop when playback stops.

**The controller does nothing.** In Game Mode, check that the game's Steam Input layout is a gamepad
one, not keyboard and mouse. The terminal output says "Controller connected" when one is found.

**A channel won't play.** Zapper retries by itself, then shows an error; A tries again. If other
channels work, the server is probably sending nothing for that one. Settings > Stream Format switches
between MPEG-TS and HLS.

**The picture is broken or stutters.** Turn off Settings > Hardware Decoding. The options panel (Menu
while watching) shows the resolution, codec and decoder in use. On the Steam Frame, software decoding
is what testing showed.

**The guide is empty.** Use Settings > Refresh Channels and Guide. If your server has a separate guide
address, enter it under Change Server or Login.

**Start over.** Settings > Sign Out, or `flatpak uninstall --delete-data net.shadoworks.Zapper`, which
also removes the app.
