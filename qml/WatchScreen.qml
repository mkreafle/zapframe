import QtQuick
import Zapper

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
    property string sleepText: "Off"
    property bool slept: false // the timer stopped playback
    property bool fullScreen

    readonly property bool settled: player.state === Player.Playing
    readonly property bool showBanner: banner || !settled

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
        { name: "Sleep Timer", value: sleepText }]
    function change(index, by) {
        if (index === 0) cycle("audio", player.audioTracks, by)
        else if (index === 1) cycle("sub", player.subtitleTracks, by)
        else if (index === 2) player.pictureMode = (player.pictureMode + by + 3) % 3
        else sleepChanged(by)
    }

    Timer { id: hide; interval: 5000; onTriggered: if (barMouse.hovered) restart(); else watch.banner = false }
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
        if (ok && slept) again()
        else if (ok && player.state === Player.Failed) player.retry()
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
            if (e.button !== Qt.LeftButton) { watch.options = false; watch.openBrowse() }
            else if (watch.options) watch.options = false
            else if (!desktop.active) { if (watch.banner) watch.openBrowse(); else watch.flash() }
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
                case Player.Loading: return "Tuning…"
                case Player.Buffering: return "Buffering…"
                case Player.Reconnecting: return "Reconnecting… (try " + watch.player.attempt + ")"
                case Player.Failed: return "This channel isn't responding"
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
            text: watch.slept ? "Press " + (gamepad.inUse ? gamepad.words.A ?? "A" : "Enter") + " to watch again." : [backend.streamProblem || (slow ? "Some channels need a moment to start." : ""), failed ? "Press " + (gamepad.inUse ? gamepad.words.A ?? "A" : "Enter") + " to try again, or change channel." : ""].filter(t => t).join("\n")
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
            Label {
                width: parent.width
                text: (watch.info.num ?? "") + "  " + (watch.info.name ?? "") + (watch.info.favourite ? "  ★" : "")
                color: Theme.primary; font { pixelSize: 19; weight: Font.Medium }
            }
            Label {
                width: parent.width
                text: watch.info.now?.title ?? (watch.info.upcoming?.length ? "Between programmes" : "No guide information"); color: Theme.text; font { pixelSize: 28; weight: Font.Medium }
            }
            Rectangle {
                visible: !!watch.info.now; width: parent.width; height: 4; radius: 2; color: Theme.outlineVariant
                Rectangle {
                    width: { watch.tick; return parent.width * Theme.progress(watch.info.now?.start ?? 0, watch.info.now?.stop ?? 0) }
                    height: 4; radius: 2; color: Theme.primary
                }
            }
            Label { text: Theme.span(watch.info.now); color: Theme.dim; font.pixelSize: 17 }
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
            entries: [["▲▼", "↑↓", "Channel", [Qt.Key_Up, Qt.Key_Down]], ["◀", "←", "List", [Qt.Key_Left]], ["Y", "G", "Guide", [Qt.Key_G]], [gamepad.oneHanded ? "R2" : "L2", "Home", "Last channel", [Qt.Key_Home]], ["X", "F", "Favourite", [Qt.Key_F]], ["☰", "O", "Options", [Qt.Key_O]]]
        }
        Row {
            visible: desktop.active
            anchors { right: parent.right; rightMargin: 24; bottom: parent.bottom; bottomMargin: 10 }
            spacing: 14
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
                    text: "‹ " + watch.optionItems[index].value + " ›"; color: parent.current ? Theme.primaryInk : Theme.dim; font.pixelSize: 17
                }
                Hover { }
                TapHandler { onTapped: { optionList.currentIndex = index; watch.change(index, 1) } }
            }
        }
        Label { anchors { left: parent.left; right: parent.right; leftMargin: 24; rightMargin: 24; bottom: parent.bottom; bottomMargin: 12 } text: watch.player.streamInfo; color: Theme.dim; font.pixelSize: 14 }
    }
}
