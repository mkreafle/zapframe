import QtQuick
import Zapframe

FocusScope {
    id: watch
    required property Player player
    property var info: ({})
    property bool banner: true
    property bool options: false
    property int tick
    signal zap(int by)
    signal lastChannel
    signal openBrowse
    signal openGuide
    signal toggleFavourite
    signal toggleFullScreen
    signal louder(int by)
    signal sleepChanged(int by)
    signal again
    signal recordAsked
    signal openRecordings
    readonly property bool film: player.recorded // a recording instead of a channel
    property bool recordingThis: false
    property string sleepText: "Off"
    property bool slept: false // the timer stopped playback
    property bool fullScreen
    // Pressing A opens the bar with the controls for pausing and going back.
    property bool steering: false
    readonly property bool onTape: film || player.rewindable && (steering || !player.live)
    function steer() { flash(); steering = player.rewindable }
    function togglePause() { player.paused = !player.paused; steer() }
    function jump(by) { player.jump(by); steer() }
    function duration(secs) {
        const s = Math.max(0, Math.round(secs)), two = n => String(n).padStart(2, "0")
        return s < 3600 ? Math.floor(s / 60) + ":" + two(s % 60) : Math.floor(s / 3600) + ":" + two(Math.floor(s / 60) % 60) + ":" + two(s % 60)
    }

    readonly property bool settled: player.state === Player.Playing
    readonly property bool showBanner: banner || !settled || player.paused

    function flash() { banner = true; hide.restart() }
    function selectedLabel(tracks) { const t = tracks.find(t => t.selected); return t ? t.label : "Off" }
    function cycle(type, tracks, by) {
        if (!tracks.length) return
        // Position 0 is "Off", then one per track.
        const at = tracks.findIndex(t => t.selected) + 1
        const next = (at + by + tracks.length + 1) % (tracks.length + 1)
        player.selectTrack(type, next ? tracks[next - 1].id : 0)
    }
    readonly property var optionItems: [
        { name: "Audio", value: selectedLabel(player.audioTracks) },
        { name: "Subtitles", value: player.subtitleTracks.length ? selectedLabel(player.subtitleTracks) : "None on this channel" },
        { name: "Picture", value: ["Fit", "Zoom", "Stretch"][player.pictureMode] },
        { name: "Sleep Timer", value: sleepText },
        ...(film || !info.id ? [] : [{ name: "Record", value: recordingThis ? "Recording now" : "Off", ask: true }])]
    function change(index, by) {
        if (index === 0) cycle("audio", player.audioTracks, by)
        else if (index === 1) cycle("sub", player.subtitleTracks, by)
        else if (index === 2) player.pictureMode = (player.pictureMode + by + 3) % 3
        else if (index === 3) sleepChanged(by)
        else { options = false; recordAsked() }
    }

    Timer { id: hide; interval: 5000; onTriggered: if (barMouse.hovered || watch.player.paused) restart(); else { watch.banner = false; watch.steering = false } }
    onSettledChanged: if (settled && visible) flash()

    Keys.onPressed: e => {
        e.accepted = true
        const ok = Theme.isOk(e) && !e.isAutoRepeat
        if (options) {
            if (e.key === Qt.Key_Up) optionList.decrementCurrentIndex()
            else if (e.key === Qt.Key_Down) optionList.incrementCurrentIndex()
            else if (e.key === Qt.Key_Left) change(optionList.currentIndex, -1)
            else if (e.key === Qt.Key_Right || ok) change(optionList.currentIndex, 1)
            else if (Theme.isBack(e) || e.key === Qt.Key_Menu || e.key === Qt.Key_O) options = false
            return
        }
        if ((e.key === Qt.Key_Space || e.key === Qt.Key_MediaTogglePlayPause || e.key === Qt.Key_MediaPause || e.key === Qt.Key_MediaPlay) && player.rewindable) { if (!e.isAutoRepeat) togglePause(); return }
        if (e.key === Qt.Key_Comma || e.key === Qt.Key_Period) return jump(e.key === Qt.Key_Comma ? -30 : 30)
        if (film) {
            if (ok) { if (player.state === Player.Failed) player.retry(); else togglePause() }
            else if (e.key === Qt.Key_Left || e.key === Qt.Key_Right) jump(e.key === Qt.Key_Left ? -30 : 30)
            else if (e.key === Qt.Key_BracketLeft || e.key === Qt.Key_BracketRight) jump(e.key === Qt.Key_BracketLeft ? -300 : 300)
            else if (Theme.isBack(e)) openRecordings()
            else if (e.key === Qt.Key_Menu || e.key === Qt.Key_O) options = true
            else if (e.key === Qt.Key_Up || e.key === Qt.Key_Down || e.key === Qt.Key_I) { if (!e.isAutoRepeat) { if (banner && !player.paused) banner = false; else flash() } }
            else if (e.key === Qt.Key_G) openGuide()
            return
        }
        if (steering && player.rewindable) {
            if (ok) return togglePause()
            if (e.key === Qt.Key_Left || e.key === Qt.Key_Right) return jump(e.key === Qt.Key_Left ? -30 : 30)
            if (e.key === Qt.Key_Home && !player.live) { player.goLive(); return flash() }
            if (Theme.isBack(e)) { if (player.paused) player.paused = false; steering = false; banner = false; return }
        }
        if (ok && slept) again()
        else if (ok && player.state === Player.Failed) player.retry()
        else if (ok && player.rewindable) steer()
        else if (ok || (e.key === Qt.Key_I && !e.isAutoRepeat)) { if (banner) banner = false; else flash() }
        else if (e.key === Qt.Key_Up || e.key === Qt.Key_PageUp || e.key === Qt.Key_BracketRight) zap(1)
        else if (e.key === Qt.Key_Down || e.key === Qt.Key_PageDown || e.key === Qt.Key_BracketLeft) zap(-1)
        else if (e.key === Qt.Key_Home) lastChannel()
        else if (e.key === Qt.Key_Left || Theme.isBack(e)) openBrowse()
        else if (e.key === Qt.Key_Right || e.key === Qt.Key_Menu || e.key === Qt.Key_O) options = true
        else if (e.key === Qt.Key_G) openGuide()
        else if (e.key === Qt.Key_F) { if (!e.isAutoRepeat) { toggleFavourite(); flash() } }
        else e.accepted = false
    }
    MouseArea {
        property point last
        anchors.fill: parent
        acceptedButtons: desktop.active ? Qt.LeftButton | Qt.RightButton | Qt.BackButton : Qt.LeftButton
        hoverEnabled: desktop.active
        cursorShape: desktop.active && !watch.showBanner && !watch.options ? Qt.BlankCursor : Qt.ArrowCursor
        onPositionChanged: e => { // small nudges don't count
            if (!desktop.active || Math.abs(e.x - last.x) + Math.abs(e.y - last.y) < 6) return
            last = Qt.point(e.x, e.y)
            watch.flash()
        }
        onClicked: e => {
            if (e.button !== Qt.LeftButton) { watch.options = false; if (watch.film) watch.openRecordings(); else watch.openBrowse() }
            else if (watch.options) watch.options = false
            else if (!desktop.active) { if (watch.banner && !watch.film) watch.openBrowse(); else watch.flash() }
            else if (watch.slept) watch.again()
            else if (watch.player.state === Player.Failed) watch.player.retry()
            else if (watch.banner) watch.banner = false
            else watch.flash()
        }
        onDoubleClicked: e => { if (desktop.active && e.button === Qt.LeftButton) watch.toggleFullScreen() }
        onWheel: e => { if (desktop.active && e.angleDelta.y) watch.louder(e.angleDelta.y > 0 ? 5 : -5) }
    }

    Column {
        anchors.centerIn: parent
        visible: !watch.settled && (watch.slept || watch.player.state !== Player.Stopped)
        spacing: 14
        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            style: Text.Outline; styleColor: "#a0000000"
            text: {
                if (watch.slept) return "The sleep timer stopped playback"
                switch (watch.player.state) {
                case Player.Loading: return watch.film ? "Opening…" : "Tuning…"
                case Player.Buffering: return "Buffering…"
                case Player.Reconnecting: return "Reconnecting… (try " + watch.player.attempt + ")"
                case Player.Failed: return watch.film ? "This recording can't be played" : "This channel isn't responding"
                }
                return ""
            }
            color: Theme.text; font { pixelSize: 28; weight: Font.Medium }
        }
        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            readonly property bool failed: watch.player.state === Player.Failed
            id: reason
            visible: failed || slow || watch.slept || backend.streamProblem
            property bool slow: false
            readonly property bool loading: watch.player.state === Player.Loading
            onLoadingChanged: slow = false
            Timer { interval: 5000; running: reason.loading; onTriggered: reason.slow = true }
            text: watch.slept ? "Press " + (gamepad.inUse ? gamepad.words.A ?? "A" : "Enter") + " to watch again." : [backend.streamProblem || (slow ? "Some channels need a moment to start." : ""), failed ? "Press " + (gamepad.inUse ? gamepad.words.A ?? "A" : "Enter") + " to try again" + (watch.film ? "." : ", or change channel.") : ""].filter(t => t).join("\n")
            horizontalAlignment: Text.AlignHCenter; lineHeight: 1.3
            color: Theme.dim; font.pixelSize: 20
        }
    }

    Rectangle {
        id: bar
        anchors { left: parent.left; right: parent.right; margins: 20 }
        height: 188
        y: watch.showBanner ? parent.height - height - 20 : parent.height
        visible: y < parent.height
        Behavior on y { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
        radius: 40; color: "#f21d2024"
        MouseArea { anchors.fill: parent; enabled: desktop.active }
        HoverHandler { id: barMouse; enabled: desktop.active }
        Rectangle { x: 24; y: 24; width: 124; height: 96; radius: 22; color: Theme.surface }
        Logo { id: bigLogo; x: 34; y: 32; width: 104; height: 80; source: watch.info.logo ?? ""; number: watch.info.num ?? "" }
        Column {
            anchors { left: bigLogo.right; leftMargin: 32; right: nextCol.left; rightMargin: 30; top: parent.top; topMargin: 22 }
            spacing: 6
            Row {
                width: parent.width; spacing: 10
                Rectangle { visible: watch.recordingThis; anchors.verticalCenter: parent.verticalCenter; width: 14; height: 14; radius: 7; color: Theme.recording }
                Label {
                    width: parent.width - 24
                    text: (watch.info.num ?? "") + "  " + (watch.info.name ?? "") + (watch.info.favourite ? "  ★" : "") + (watch.film ? "  ·  recorded " + Theme.day(watch.info.now?.start ?? 0) : "")
                    color: Theme.primary; font { pixelSize: 19; weight: Font.Medium }
                }
            }
            Label {
                width: parent.width
                text: watch.info.now?.title ?? (watch.info.upcoming?.length ? "Between programmes" : "No guide information"); color: Theme.text; font { pixelSize: 28; weight: Font.Medium }
            }
            Item { // the tape, from its oldest to its newest part
                visible: watch.onTape; width: parent.width; height: 14
                readonly property real part: Math.max(0, Math.min(1, (watch.player.position - watch.player.oldest) / Math.max(1, watch.player.newest - watch.player.oldest)))
                Rectangle { width: parent.width; height: 6; radius: 3; anchors.verticalCenter: parent.verticalCenter; color: Theme.outline }
                Rectangle { width: parent.width * parent.part; height: 6; radius: 3; anchors.verticalCenter: parent.verticalCenter; color: Theme.primary }
                Repeater { // commercials
                    model: watch.film ? watch.info.now?.breaks ?? [] : []
                    Rectangle {
                        required property var modelData
                        x: parent.width * modelData.from / Math.max(1, watch.player.newest); width: parent.width * (modelData.to - modelData.from) / Math.max(1, watch.player.newest)
                        height: 6; radius: 3; anchors.verticalCenter: parent.verticalCenter; color: "#e6c36a"; opacity: 0.8
                    }
                }
                Rectangle { x: (parent.width - width) * parent.part; width: 14; height: 14; radius: 7; color: Theme.primary }
                MouseArea {
                    anchors { fill: parent; margins: -8 }
                    enabled: desktop.active; cursorShape: Qt.PointingHandCursor
                    onClicked: e => { watch.jump(watch.player.oldest + (e.x - 8) / parent.width * (watch.player.newest - watch.player.oldest) - watch.player.position) }
                }
            }
            Rectangle {
                visible: !!watch.info.now && !watch.onTape; width: parent.width; height: 4; radius: 2; color: Theme.outlineVariant
                Rectangle {
                    width: { watch.tick; return parent.width * Theme.progress(watch.info.now?.start ?? 0, watch.info.now?.stop ?? 0) }
                    height: 4; radius: 2; color: Theme.primary
                }
            }
            Label { visible: !watch.onTape; text: Theme.span(watch.info.now); color: Theme.dim; font.pixelSize: 17 }
            Label {
                visible: watch.onTape; width: parent.width; font.pixelSize: 17; color: watch.player.live ? Theme.dim : Theme.primary
                text: watch.film ? (watch.player.paused ? "Paused   ·   " : "") + watch.duration(watch.player.position) + " of " + watch.duration(watch.player.newest) + (watch.player.growing ? ", still recording" : "") + (watch.info.now?.subtitle ? "   ·   " + watch.info.now.subtitle : "")
                    : (watch.player.paused ? "Paused" : watch.player.live ? "Live" : watch.duration(watch.player.newest - watch.player.position) + " behind live")
                    + "   ·   " + Theme.clock(watch.player.position) + "   ·   you can go back " + watch.duration(watch.player.position - watch.player.oldest)
            }
        }
        Column {
            id: nextCol
            anchors { right: parent.right; rightMargin: 36; top: parent.top; topMargin: 22 }
            width: 260; spacing: 6
            Label { text: { watch.tick; return Theme.clock(Date.now() / 1000) } color: Theme.text; font.pixelSize: 24 }
            Label { visible: watch.info.upcoming?.length ?? 0; text: "Next at " + Theme.clock(watch.info.upcoming?.[0]?.start ?? 0); color: Theme.primary; font.pixelSize: 16 }
            Label { width: parent.width; text: watch.info.upcoming?.[0]?.title ?? ""; color: Theme.text; font.pixelSize: 18 }
        }
        Hints {
            anchors { left: parent.left; leftMargin: 28; bottom: parent.bottom; bottomMargin: 18 }
            entries: watch.film ? [["A", "Enter", watch.player.paused ? "Play" : "Pause", [Qt.Key_Return]], ["◀▶", "←→", "30 seconds", [Qt.Key_Left, Qt.Key_Right]], [gamepad.oneHanded ? "R1" : "L1 R1", "[ ]", "5 minutes", [Qt.Key_BracketLeft, Qt.Key_BracketRight]], ["B", "Esc", "Recordings", [Qt.Key_Escape]], ["☰", "O", "Options", [Qt.Key_O]]]
                : watch.onTape && watch.steering ? [["A", "Enter", watch.player.paused ? "Play" : "Pause", [Qt.Key_Return]], ["◀▶", "←→", "30 seconds", [Qt.Key_Left, Qt.Key_Right]]]
                    .concat(watch.player.live ? [] : [[gamepad.oneHanded ? "R2" : "L2", "Home", "Live", [Qt.Key_Home]]]).concat([["▲▼", "↑↓", "Channel", [Qt.Key_Up, Qt.Key_Down]], ["B", "Esc", watch.player.paused ? "Play and close" : "Close", [Qt.Key_Escape]]])
                : (watch.player.rewindable ? [["A", "Enter", "Pause, rewind", [Qt.Key_Return]]] : []).concat([["▲▼", "↑↓", "Channel", [Qt.Key_Up, Qt.Key_Down]], ["◀", "←", "List", [Qt.Key_Left]], ["Y", "G", "Guide", [Qt.Key_G]], [gamepad.oneHanded ? "R2" : "L2", "Home", "Last channel", [Qt.Key_Home]], ["X", "F", "Favourite", [Qt.Key_F]], ["☰", "O", "Options", [Qt.Key_O]]])
        }
        Row {
            visible: desktop.active
            anchors { right: parent.right; rightMargin: 24; bottom: parent.bottom; bottomMargin: 10 }
            spacing: 14
            IconButton { visible: watch.player.rewindable; icon: watch.player.paused ? "play_arrow_fill1" : "pause"; onClicked: watch.togglePause() }
            VolumeControl { }
            IconButton { icon: watch.fullScreen ? "fullscreen_exit" : "fullscreen"; onClicked: watch.toggleFullScreen() }
        }
    }

    Rectangle {
        visible: watch.options
        anchors { right: parent.right; rightMargin: 32; verticalCenter: parent.verticalCenter }
        width: 460; height: optionList.height + 96; radius: 32; color: "#f21d2024"
        MouseArea { anchors.fill: parent }
        Label { x: 24; y: 18; text: "Options"; color: Theme.text; font { pixelSize: 22; weight: Font.Medium } }
        ListView {
            id: optionList
            x: 14; y: 56; width: parent.width - 28; height: contentHeight; interactive: false; spacing: 4
            model: watch.optionItems.length
            delegate: Rectangle {
                required property int index
                readonly property bool current: ListView.isCurrentItem
                width: ListView.view.width; height: 52; radius: 26
                color: current ? Theme.primary : "transparent"
                Label { x: 14; anchors.verticalCenter: parent.verticalCenter; text: watch.optionItems[index].name; color: parent.current ? Theme.primaryInk : Theme.text; font.pixelSize: 19 }
                Label {
                    anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                    width: 270; horizontalAlignment: Text.AlignRight
                    text: watch.optionItems[index].ask ? watch.optionItems[index].value : "‹ " + watch.optionItems[index].value + " ›"; color: parent.current ? Theme.primaryInk : Theme.dim; font.pixelSize: 17
                }
                Hover { }
                TapHandler { onTapped: { optionList.currentIndex = index; watch.change(index, 1) } }
            }
        }
        Label { anchors { left: parent.left; right: parent.right; leftMargin: 24; rightMargin: 24; bottom: parent.bottom; bottomMargin: 12 } text: watch.player.streamInfo; color: Theme.dim; font.pixelSize: 14 }
    }
}
