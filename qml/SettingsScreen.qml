import QtQuick
import Zapframe

FocusScope {
    id: settings
    property string streamInfo
    signal leaveLeft
    signal editAccount
    signal editPlaylist
    signal toggleFullScreen
    signal monitorChosen
    property bool fullScreen
    property Item keyboard
    property Item choices
    property bool tapeStored
    property bool watching
    property bool sharing: false
    readonly property var sizes: [5, 10, 20, 50, 100]
    readonly property int sizeAt: Math.max(0, sizes.indexOf(backend.rewindSize))
    readonly property string rewindShare: { backend.rewindPlace; return backend.share("rewind").address }
    readonly property string recordingsShare: { backend.recordingsPlace; return backend.share("recordings").address }
    function askRecordings() { sharing = true; shareForm.open("recordings", "Recordings go into folders that Jellyfin, Plex and Kodi understand, with descriptions and pictures.") }
    function askShare() { sharing = true; shareForm.open("rewind", "The part of a channel that you can go back to is kept here while you watch, and deleted afterwards.") }

    // kind: switch, choice or action
    readonly property bool tuner: backend.source === "hdhr"
    readonly property int sourceAt: backend.sources.findIndex(s => s.id === backend.source)
    // First is no preference. One that was picked but is unplugged counts as that, and is remembered.
    readonly property var monitors: [{ name: "", info: "Full screen opens on the monitor the window is on." }].concat(desktop.monitors)
    readonly property int monitorAt: Math.max(0, monitors.findIndex(m => m.name === backend.monitor))
    readonly property var items: [
        ...(backend.sources.length > 1 ? [{ key: "source", kind: "choice", name: "TV Source", options: backend.sources.map(s => s.name), at: sourceAt,
            note: tuner ? "Watching " + backend.tunerInfo + "." : "Each source has its own favourites and recent channels." }] : []),
        { key: "awake", kind: "switch", name: "Keep Screen On", on: backend.keepAwake, note: "Stops dimming and sleep while TV plays.\n" + (headset.worn ? keepAwake.status : "The headset is off, so it may sleep.") },
        { key: "resume", kind: "switch", name: "Start with Last Channel", on: backend.resumeLast, note: "Goes straight to TV when the app opens." },
        ...(desktop.active ? [{ key: "full", kind: "switch", name: "Full Screen", on: fullScreen, note: "F11 or a double-click on the picture does the same. The window's size is remembered." }] : []),
        ...(desktop.active && desktop.monitors.length > 1 ? [{ key: "monitor", kind: "choice", name: "Monitor", options: monitors.map(m => m.name || "Any"), at: monitorAt,
            note: (monitorAt ? "Full screen uses this one: " + monitors[monitorAt].info + "." : monitors[0].info) }] : []),
        { key: "hw", kind: "switch", name: "Hardware Decoding", on: backend.hardwareDecoding, note: "Saves battery. Turn off if the picture is garbled." + (streamInfo ? "\nNow playing: " + streamInfo : "") },
        ...(backend.source !== "iptv" ? [] : [{ key: "format", kind: "choice", name: "Stream Format", options: ["MPEG-TS", "HLS"], at: backend.format === "ts" ? 0 : 1, note: "MPEG-TS starts faster. The other one is tried automatically if a channel keeps failing. Applies from the next channel change." }]),
        { key: "discord", kind: "choice", name: "Show on Discord", options: ["Off", "Zapframe Only", "Channel"], at: backend.discord,
            note: ["Lets your Discord friends see that you are watching TV.", "Friends see that you are watching, but not what.", "Friends see the channel, the programme and what it is about."][backend.discord]
                + (backend.discord ? discord.connected ? "\nConnected to Discord." : "\nDiscord isn't running on this device, or can't be reached." : "") },
        { key: "rewind", kind: "choice", name: "Rewind Space", options: ["Memory", "This Device", "Network"], at: backend.rewindPlace,
            note: ["Pause and go back about 10 to 25 minutes in HD. Nothing is written to a drive.",
                   "Uses this device's drive for longer rewinding, about 2 to 8 GB for an hour of HD. Deleted when you change channel.",
                   "Uses " + (rewindShare || "a network share") + ". Deleted when you change channel."][backend.rewindPlace]
                + (!backend.rewindPlace ? "" : watching && tapeStored ? "\nIn use now." : "\nApplies from the next channel change. If it can't be reached, memory is used.") },
        ...(backend.rewindPlace ? [{ key: "size", kind: "choice", name: "Rewind Limit", options: sizes.map(s => s + " GB"), at: sizeAt, note: "The oldest part is deleted when this is full. " + sizes[sizeAt] + " GB is about " + Math.round(sizes[sizeAt] / 8) + " to " + Math.round(sizes[sizeAt] / 2) + " hours of HD." }] : []),
        ...(backend.rewindPlace === 2 ? [{ key: "share", kind: "action", name: "Change Rewind Share", note: rewindShare }] : []),
        backend.hasRecorder ? { key: "recorder", kind: "action", name: "Recorder", note: backend.recorderInfo + "\nIt records everything you choose, also while this device is off." }
            : { key: "recorder", kind: "action", name: "Add a Recorder", note: "Zapframe Recorder runs on a server, such as Unraid, and records while your devices are off." + (backend.recorderFound ? "\nThere is one at " + host(backend.recorderFound) + "." : "") },
        ...(backend.hasRecorder ? [] : [{ key: "recordings", kind: "choice", name: "Recordings Folder", options: ["This Device", "Network"], at: backend.recordingsPlace - 1,
            note: backend.recordingsFolder + "\nHD takes about 2 to 8 GB an hour. Recording stops while there is less than 1 GB free on this device." }]),
        ...(backend.recordingsPlace === 2 && !backend.hasRecorder ? [{ key: "recshare", kind: "action", name: "Change Recordings Share", note: recordingsShare + "\nIf it can't be reached, recordings are kept on this device until it is back." }] : []),
        { key: "margin", kind: "choice", name: "Record Longer", options: ["Exact", "1 + 3", "2 + 5", "5 + 15"], at: backend.recordingsMargin,
            note: ["Records exactly the time in the guide. The end may be missing.", "Begins 1 minute early and ends 3 minutes late.", "Begins 2 minutes early and ends 5 minutes late.", "Begins 5 minutes early and ends 15 minutes late."][backend.recordingsMargin] },
        { key: "marks", kind: "switch", name: "Mark Commercials", on: backend.markCommercials, note: "Looks for commercial breaks after recording and saves where they are next to the video, for programs that can skip or cut them. The video itself isn't changed." },
        { key: "convert", kind: "choice", name: "Convert Recordings", options: ["Off", "MP4"], at: backend.convertRecordings ? 1 : 0,
            note: backend.convertRecordings ? "New recordings become MP4 files once they are finished, or MKV if the channel's format doesn't fit into MP4. Picture and sound stay the same." : "Recordings stay as the channel sent them, in TS files." },
        { key: "hide", kind: "action", name: "Hide Channels", note: "Leave out the channels you don't watch." + (backend.hiddenCount ? " " + backend.hiddenCount + " hidden now." : "") },
        { key: "refresh", kind: "action", name: backend.busy ? "Refreshing…" : "Refresh Channels and Guide", note: (backend.error || backend.guideStatus) + "\nVersion " + backend.version },
        { key: "account", kind: "action", name: backend.hasAccount ? "Change Server or Login" : "Add an IPTV Server", note: backend.hasAccount ? backend.account.user + " on " + backend.account.server : "Sign in to an Xtream Codes server." },
        { key: "playlist", kind: "action", name: backend.hasPlaylist ? "Change M3U Playlist" : "Add an M3U Playlist", note: "Live channels from a playlist's address on the web or your network." },
        ...(backend.hasTuner ? [] : [{ key: "tuner", kind: "action", name: "Add an HDHomeRun", note: "None was found on this network, but you can enter its address." + (backend.error ? "\n" + backend.error : "") }]),
        ...(backend.hasAccount ? [{ key: "signout", kind: "action", name: "Sign Out of IPTV", note: "Removes the saved login from this device." }] : []),
        ...(backend.hasPlaylist ? [{ key: "unlist", kind: "action", name: "Remove M3U Playlist", note: "Removes its address, favourites and recent channels from this device." }] : [])]

    function host(address) { return address.replace(/^https?:\/\//, "").replace(/:47853$/, "") }
    function letIn() {
        choices.ask("Add Another Device", "On the other device, open Settings and choose Add a Recorder.\n\nAddress:  " + host(backend.recorderAddress) + (backend.recorderAway && backend.recorderAway !== backend.recorderAddress ? "\nOver Tailscale:  " + host(backend.recorderAway) : "") + "\nPairing code:  " + backend.recorderCode
            + "\n\nThe code works for one device, then there is a new one here.", [{ name: "Done", run: () => {} }])
    }
    function putOut() {
        choices.ask("Remove a Device", "It can't see or change recordings any more until it is paired again.", backend.recorderDevices.filter(d => !d.you)
            .map(d => ({ name: d.name || "Unnamed device", run: () => backend.unpairDevice(d.id) })).concat([{ name: "Cancel", run: () => {} }]))
    }
    function recorder() {
        const others = backend.recorderDevices.filter(d => !d.you)
        if (backend.hasRecorder)
            return choices.ask("Recorder", backend.recorderInfo + (others.length ? "\nAlso paired: " + others.map(d => d.name || "Unnamed device").join(", ") : ""), [
                ...(backend.recorderCode ? [{ name: "Add Another Device", note: "Shows the pairing code.", run: letIn }] : []),
                ...(others.length ? [{ name: "Remove a Device", run: putOut }] : []), { name: "Send It My TV Sources", note: "After you changed a login or added a source here.", run: () => backend.sendSources() },
                { name: "Disconnect", note: "It keeps its schedule and recordings.", run: () => backend.removeRecorder() }, { name: "Cancel", run: () => {} }])
        keyboard.open("Address of the recorder", backend.recorderFound ? host(backend.recorderFound) : "", false, null, (ok, address) => {
            focusContent()
            if (ok && address) Qt.callLater(() => keyboard.open("Pairing code, from the recorder's log or a paired device", "", false, null, (ok, code) => { if (ok && code) backend.addRecorder(address, code); focusContent() }))
        })
    }
    property string last // used; some choices bring other rows along, also later
    function activate(key, by) {
        const n = backend.sources.length
        if (key === "source") backend.source = backend.sources[(sourceAt + (by ?? 1) + n) % n].id
        else if (key === "playlist") editPlaylist()
        else if (key === "unlist") backend.removePlaylist()
        else if (key === "tuner") keyboard.open("HDHomeRun address", "", false, null, (ok, text) => { if (ok) backend.addTuner(text); focusContent() })
        else if (key === "full") toggleFullScreen()
        else if (key === "monitor") { backend.monitor = monitors[(monitorAt + (by ?? 1) + monitors.length) % monitors.length].name; monitorChosen() }
        else if (key === "discord") backend.discord = (backend.discord + (by ?? 1) + 3) % 3
        else if (key === "awake") backend.keepAwake = !backend.keepAwake
        else if (key === "resume") backend.resumeLast = !backend.resumeLast
        else if (key === "hw") backend.hardwareDecoding = !backend.hardwareDecoding
        else if (key === "format") backend.format = backend.format === "ts" ? "m3u8" : "ts"
        else if (key === "rewind") {
            const at = (backend.rewindPlace + (by ?? 1) + 3) % 3
            if (at === 2 && !rewindShare) askShare()
            else backend.rewindPlace = at
        } else if (key === "size") backend.rewindSize = sizes[(sizeAt + (by ?? 1) + sizes.length) % sizes.length]
        else if (key === "share") askShare()
        else if (key === "recorder") recorder()
        else if (key === "recordings") { if (backend.recordingsPlace === 1 && !recordingsShare) askRecordings(); else backend.recordingsPlace = 3 - backend.recordingsPlace }
        else if (key === "recshare") askRecordings()
        else if (key === "margin") backend.recordingsMargin = (backend.recordingsMargin + (by ?? 1) + 4) % 4
        else if (key === "marks") backend.markCommercials = !backend.markCommercials
        else if (key === "convert") backend.convertRecordings = !backend.convertRecordings
        else if (key === "hide") { hiding = true; hideList.open(currentId) }
        else if (key === "refresh") { if (!backend.busy) backend.reload() }
        else if (key === "account") editAccount()
        else backend.logout()
        last = key
    }
    property int currentId
    property bool hiding: false
    function open() { backend.findRecorder(); last = ""; hiding = false; sharing = false; list.currentIndex = 0 }
    function focusContent() { if (sharing) shareForm.forceActiveFocus(); else if (hiding) hideList.forceActiveFocus(); else list.forceActiveFocus() }
    HideList { id: hideList; anchors.fill: parent; visible: settings.hiding; onDone: { settings.hiding = false; list.forceActiveFocus() } }

    ShareForm {
        id: shareForm
        anchors.fill: parent; visible: settings.sharing; keyboard: settings.keyboard
        onDone: saved => { settings.sharing = false; const rewind = shareForm.which === "rewind"
            if (saved) { if (rewind) backend.rewindPlace = 2; else backend.recordingsPlace = 2 }
            list.forceActiveFocus(); list.currentIndex = settings.items.findIndex(i => i.key === (rewind ? "rewind" : "recordings")) }
    }

    ListView {
        id: list
        focus: true; visible: !settings.hiding && !settings.sharing
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: note.top; bottomMargin: 12 }
        spacing: 6; clip: true
        model: settings.items.length // rows stay put when a value changes
        onModelChanged: Qt.callLater(() => { const at = settings.items.findIndex(i => i.key === settings.last); if (at >= 0) currentIndex = at })
        boundsBehavior: Flickable.StopAtBounds
        highlightMoveDuration: 80
        delegate: Rectangle {
            required property int index
            readonly property var entry: settings.items[index]
            width: ListView.view.width; height: 64; radius: 32
            color: entry.kind === "action" ? Theme.secondary : "transparent"
            border { width: ListView.isCurrentItem && list.activeFocus ? 3 : 0; color: Theme.primary }
            Label {
                anchors { left: parent.left; leftMargin: 26; verticalCenter: parent.verticalCenter }
                text: entry.name; font { pixelSize: 21; weight: Font.Medium }
                color: entry.kind === "action" ? Theme.secondaryInk : Theme.text
            }
            Rectangle { // switch
                visible: entry.kind === "switch"
                anchors { right: parent.right; rightMargin: 24; verticalCenter: parent.verticalCenter }
                width: 65; height: 40; radius: 20
                color: entry.on ? Theme.primary : Theme.highest
                border { width: entry.on ? 0 : 2; color: Theme.outline }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    x: entry.on ? parent.width - width - 5 : 10
                    Behavior on x { NumberAnimation { duration: 120 } }
                    width: entry.on ? 30 : 20; height: width; radius: width / 2
                    color: entry.on ? Theme.primaryInk : Theme.outline
                    Icon { anchors.centerIn: parent; visible: entry.on ?? false; name: "check"; size: 20; color: Theme.primary }
                }
            }
            Row { // segmented buttons
                id: segments
                readonly property real each: Math.min(172, 780 / (entry.options?.length ?? 1))
                visible: entry.kind === "choice"
                anchors { right: parent.right; rightMargin: 24; verticalCenter: parent.verticalCenter }
                spacing: -1
                Repeater {
                    model: entry.options ?? []
                    Rectangle {
                        required property string modelData
                        required property int index
                        readonly property bool on: entry.at === index
                        width: segments.each; height: 46
                        topLeftRadius: index ? 0 : 23; bottomLeftRadius: topLeftRadius
                        topRightRadius: index === entry.options.length - 1 ? 23 : 0; bottomRightRadius: topRightRadius
                        color: on ? Theme.secondary : "transparent"
                        border { width: 1; color: Theme.outline }
                        Row {
                            anchors.centerIn: parent; spacing: 8
                            Icon { visible: on; name: "check"; size: 20; color: Theme.secondaryInk; anchors.verticalCenter: parent.verticalCenter }
                            Label { text: modelData; font.weight: Font.Medium; color: on ? Theme.secondaryInk : Theme.text }
                        }
                    }
                }
            }
            Hover { }
            TapHandler {
                onTapped: p => {
                    list.currentIndex = index; list.forceActiveFocus()
                    const at = entry.kind === "choice" ? Math.floor((p.position.x - segments.x) / (segments.each - 1)) : -1
                    if (at < 0 || at >= entry.options.length) settings.activate(entry.key)
                    else if (at !== entry.at) settings.activate(entry.key, at - entry.at)
                }
            }
        }
        Keys.onPressed: e => {
            const item = settings.items[currentIndex]
            e.accepted = true
            if (Theme.isOk(e)) { if (!e.isAutoRepeat) settings.activate(item.key) }
            else if (e.key === Qt.Key_Left && !(item.kind === "choice" && item.at > 0)) { if (!e.isAutoRepeat) settings.leaveLeft() }
            else if (e.key === Qt.Key_Left) settings.activate(item.key, -1)
            else if (e.key === Qt.Key_Right && item.kind === "choice" && item.at < item.options.length - 1) settings.activate(item.key, 1)
            else e.accepted = false
        }
    }
    ScrollHandle { view: list; opacity: settings.hiding || settings.sharing ? 0 : 1; enabled: opacity > 0 }
    Label {
        id: note
        visible: !settings.hiding && !settings.sharing
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 26 }
        height: 72; wrapMode: Text.WordWrap; maximumLineCount: 3
        text: settings.items[list.currentIndex]?.note ?? ""
        color: Theme.dim; font.pixelSize: 17; lineHeight: 1.15
    }
}
