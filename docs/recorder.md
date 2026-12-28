# Zapframe Recorder

A small program for a server that is always on, such as Unraid. It records while your other devices are off, and every
Zapframe you pair with it, on Linux or on a TV, sees the same schedule and recordings and can play them.

Without a server, Zapframe on Linux can [record by itself](../README.md#recording), as long as it is open. The TV app always
needs the recorder.

You need a server that runs Docker containers, on the same network as your devices, and room for the recordings: about 2 to
8 GB for an hour of HD.

## Install on Unraid

1. Open a terminal in Unraid (the `>_` button at the top) and download the template:

   ```sh
   wget -O /boot/config/plugins/dockerMan/templates-user/my-zapframe-recorder.xml https://raw.githubusercontent.com/mkreafle/zapframe/main/docker/unraid.xml
   ```

2. On the **Docker** page choose **Add Container**, and pick **zapframe-recorder** under **Template**.
3. Set **Recordings** to a folder for them, such as `/mnt/user/media/tv-recordings`. **Settings** can stay as it is.
4. Choose **Apply**.
5. Click the container's icon and choose **WebUI**. The page shows the pairing code until the first device is paired. Later codes are on
   paired devices, and in the container's **Logs**.

## Install elsewhere

With Docker Compose:

```yaml
services:
  zapframe-recorder:
    image: ghcr.io/mkreafle/zapframe-recorder:latest
    network_mode: host
    restart: unless-stopped
    environment:
      TZ: America/New_York   # your time zone
      PUID: 1000             # the user and group that should own the recordings
      PGID: 1000
    volumes:
      - ./config:/config
      - /path/to/recordings:/recordings
```

The pairing code is on the page `http://<server>:47853` until the first device is paired, and in `docker compose logs zapframe-recorder`.

## Pair your devices

1. In Zapframe, open **Settings > Add a Recorder**. The recorder's address is filled in if Zapframe found it on the network.
   Otherwise type the address of the server.
2. Enter the pairing code.
3. On the first device, choose **Send It My TV Sources**. The recorder needs your IPTV login, playlist and HDHomeRun address
   to record by itself.

You can pair as many devices as you like. The code works once. For the next device, find the new one on any paired Zapframe under
**Settings > Recorder > Add Another Device**, or in the log. **Remove a Device** in the same place shuts one out.

Changed your login or added a source? Choose **Settings > Recorder > Send It My TV Sources** again.

## Away from home, with Tailscale

[Tailscale](https://tailscale.com) lets your devices reach the recorder from anywhere without opening it to the internet.

1. Install Tailscale on the server itself, not only in another container. On Unraid that is the Tailscale plugin from **Apps**.
2. Install Tailscale on the device you travel with, and sign in to the same account.
3. Pair the device as described above, best while you are at home.

That is all. The recorder tells paired devices its Tailscale address, and they change to it when the home address doesn't answer, and back
again. The first time, that can take half a minute.

To pair a device while away, type the recorder's Tailscale name or address, because it can't be found by itself there. The address is in the
recorder's log ("Away from home") and under **Settings > Recorder > Add Another Device** on a paired Zapframe.

- If the recorder's log doesn't show an address, set `ZAPFRAME_ADDRESS` to it, see [Settings](#settings).
- This is only about the recorder. To watch live TV away from home, your IPTV server's address must work there as well.
- The recorder uses the TV addresses that your devices send it, so those have to work on the server. An address from home does. A Tailscale name may not work
  inside the container; use the number.

## Record

Choose a programme in the guide, or open the options while watching, then **Record**, **Record Every Episode** or
**Record New Episodes**. The **Recordings** page in the side bar shows what is recorded and scheduled, and your series. A recording
can be played while it is still running.

Two recordings on one channel share a tuner or connection. Otherwise each channel takes one of its own; Zapframe warns you
when you schedule more than an HDHomeRun has tuners for.

## Files

```
Movies/The Mask (1994)/The Mask (1994).ts
Shows/Stargate Atlantis/Season 04/Stargate Atlantis - S04E15 - Outcast.ts
```

An episode without a number in the guide goes by its date. Next to the video, as far as the guide has it:

| File | Holds |
|---|---|
| `.nfo` | Title, description, date, cast, genre and rating |
| `poster`, `fanart`, `-thumb` pictures | From the guide |
| `.edl` | Commercial breaks in seconds, in the format Kodi reads |
| `.txt` | The same breaks as frame numbers, in Comskip's format |

**Jellyfin, Plex, Kodi:** add `Movies` as a library of films and `Shows` as a library of series. Jellyfin and Kodi can read the `.nfo`
files. Jellyfin needs a plugin to make use of `.edl` files.

**Commercials** are found after a recording ends, by black and silent moments and by the channel's logo. The video isn't changed. The marks can
be some seconds off or miss a break, so check them before you let a program cut anything. **Settings > Mark Commercials**
turns this off.

**Convert Recordings** (Settings, off at first) turns new recordings into MP4 files once they are finished. Channels whose format
doesn't fit into MP4, such as MPEG-2 video from an antenna, become MKV files. Picture and sound are copied as they are, so nothing gets
worse, it takes seconds to minutes, and the file is about the same size. The original is deleted only after the new file is complete
and has been checked. The commercial marks, description and pictures stay valid. A few things to know:

- It needs room for a second copy of the recording, plus 1 GB, while it works.
- A recording that somebody is watching is converted later.
- A recording stays a TS file if the format of its picture or sound changes in the middle, which only TS can hold.
- Recordings from before you turned it on stay as they are.

While it records, the video is in the hidden folder `.zapframe-recording`. Leave that alone; it is moved to its place at the end.

## Settings

| Variable | Meaning | Normally |
|---|---|---|
| `PUID`, `PGID` | User and group that own the recordings | 99, 100 (Unraid's) |
| `UMASK` | Permissions of new files | 000 |
| `TZ` | Time zone; Unraid sets it by itself | UTC |
| `ZAPFRAME_NAME` | Name shown in Zapframe, taken at the first start | The server's name |
| `ZAPFRAME_ADDRESS` | Address for devices away from home, such as `100.64.0.5` | The server's Tailscale address |
| `ZAPFRAME_PORT` | Port for devices (TCP) and for being found (UDP) | 47853 |

How much longer than the guide says it records is set in Zapframe under **Record Longer**, for all devices.

## Safety

- The settings folder holds your TV login, unencrypted. Don't share it or put it in a public share.
- Devices talk to the recorder without encryption. **Don't open its port to the internet.** Use [Tailscale](#away-from-home-with-tailscale) or another VPN from outside.
- Anyone who has a paired device can see, schedule and delete recordings.

## If something doesn't work

**Zapframe doesn't find it.** Type the server's address yourself. Being found needs host networking and the same network, not
a guest network.

**The code is refused.** Each code works for one device; look for the newest. After five wrong tries, wait a minute.

**"The recorder doesn't have this TV source yet."** Send it your TV sources, as above. The recorder must also reach them: an address
that only works on your device isn't enough.

**A recording says "Waiting for the recordings folder".** The recorder can't write there. Check that the folder is there and has room; it tries again by itself.

**Files can't be deleted from another computer.** Set `PUID` and `PGID` to the user that owns your shares.

**Moving to another server.** Take the settings folder along, and your devices stay paired with it. If the address is new, choose
**Disconnect** in Zapframe and pair again.

## Build it yourself

    docker build -f docker/Dockerfile -t zapframe-recorder .
