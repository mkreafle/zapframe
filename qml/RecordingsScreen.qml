import QtQuick
import Zapframe

// What was recorded, what will be, and the shows of which every episode is recorded.
FocusScope {
    id: page
    property int tick
    property Item choices
    property string playing // the recording on screen now
    signal play(string id, bool fromStart)
    signal leaveLeft
    signal removing(string id)

    property string group: "done"
    onVisibleChanged: backend.watchRecorder(visible)
    readonly property var all: backend.recordings
    readonly property var planned: all.filter(r => r.state === "planned").reverse()
    readonly property var done: all.filter(r => r.state !== "planned")
    readonly property var series: backend.series
    readonly property var groups: [{ id: "done", name: "Recorded" }, { id: "planned", name: "Scheduled" + (planned.length ? " (" + planned.length + ")" : "") }]
        .concat(series.length || group === "series" ? [{ id: "series", name: "Series" }] : [])
    readonly property var shown: group === "done" ? done : group === "planned" ? planned : series
    readonly property var one: shown[Math.min(list.currentIndex, shown.length - 1)] ?? null
    readonly property bool playable: !!one && group === "done" && one.state !== "failed" && one.size > 0

    function open() { if (group === "series" && !series.length) group = "done"; list.currentIndex = Math.max(0, group === "done" ? done.findIndex(r => r.id === playing) : 0) }
    function focusContent() { if (shown.length) list.forceActiveFocus(); else chips.forceActiveFocus() }
    function setGroup(id) { group = id; list.currentIndex = 0; list.positionViewAtBeginning() }
    function step(by) { const n = groups.length; setGroup(groups[(Math.max(0, groups.findIndex(g => g.id === group)) + by + n) % n].id); focusContent() }

    function bytes(n) { return n >= 1e9 ? (n / 1e9).toFixed(1) + " GB" : Math.round(n / 1e6) + " MB" }
    function length(secs) { const m = Math.round(secs / 60); return m < 60 ? m + " min" : Math.floor(m / 60) + " h " + String(m % 60).padStart(2, "0") + " min" }
    function state(r) {
        switch (r.state) {
        case "running": return "Recording, until " + Theme.clock(r.stop)
        case "finishing": return "Saving…"
        case "waiting": return "Waiting for the recordings folder"
        case "failed": return "Failed"
        }
        return ""
    }
    function options(r) {
        if (!r) return
        if (group === "series")
            return choices.ask(r.title, r.onlyNew ? "New episodes" : "Every episode", [
                { name: "Stop Recording the Series", note: "Keeps what was recorded and takes back what is scheduled.", run: () => backend.removeSeries(r.id) }, { name: "Cancel", run: () => {} }])
        const items = []
        if (r.state === "planned") items.push({ name: "Don't Record", run: () => backend.stopRecording(r.id) })
        else {
            if (playable) {
                items.push({ name: r.position > 30 ? "Continue at " + clock(r.position) : "Play", run: () => play(r.id, false) })
                if (r.position > 30) items.push({ name: "Play from the Beginning", run: () => play(r.id, true) })
            }
            if (r.state === "running") items.push({ name: "Stop Recording", note: "Keeps the part that is recorded.", run: () => backend.stopRecording(r.id) })
            else if (r.state === "failed") items.push({ name: "Remove from the List", run: () => remove(r) })
            else if (r.state !== "finishing") items.push({ name: "Delete", run: () => Qt.callLater(() => choices.ask("Delete this recording?", r.title + (r.subtitle ? "  ·  " + r.subtitle : ""), [
                { name: "Keep", run: () => {} }, { name: "Delete", note: "Deletes " + bytes(r.size) + " from the recordings folder.", run: () => remove(r) }])) })
        }
        items.push({ name: "Cancel", run: () => {} })
        choices.ask(r.title, [r.subtitle, r.num + "  " + r.name].filter(t => t).join("  ·  "), items)
    }
    function remove(r) { removing(r.id); backend.deleteRecording(r.id); if (!shown.length) chips.forceActiveFocus() }
    function clock(secs) {
        const s = Math.floor(secs), two = n => String(n).padStart(2, "0")
        return s < 3600 ? Math.floor(s / 60) + ":" + two(s % 60) : Math.floor(s / 3600) + ":" + two(Math.floor(s / 60) % 60) + ":" + two(s % 60)
    }

    Keys.onPressed: e => {
        e.accepted = true
        if (e.key === Qt.Key_BracketLeft) step(-1)
        else if (e.key === Qt.Key_BracketRight) step(1)
        else e.accepted = false
    }
    ListView {
        id: chips
        width: parent.width; height: 48
        orientation: ListView.Horizontal; spacing: 10; interactive: false; keyNavigationEnabled: true
        model: page.groups
        onModelChanged: Qt.callLater(sync)
        onActiveFocusChanged: if (activeFocus) sync()
        function sync() { currentIndex = Math.max(0, page.groups.findIndex(g => g.id === page.group)) }
        delegate: Chip {
            required property var modelData
            required property int index
            text: modelData.name; icon: ""
            selected: page.group === modelData.id
            focused: ListView.isCurrentItem && chips.activeFocus
            onTapped: { page.setGroup(modelData.id); page.focusContent() }
        }
        Keys.onPressed: e => {
            e.accepted = true
            if (Theme.isOk(e)) { if (!e.isAutoRepeat) { page.setGroup(page.groups[currentIndex].id); page.focusContent() } }
            else if (e.key === Qt.Key_Left && currentIndex === 0) page.leaveLeft()
            else if (e.key === Qt.Key_Down) page.focusContent()
            else e.accepted = false
        }
    }
    Label {
        id: summary
        anchors { top: chips.bottom; topMargin: 10 }
        width: parent.width
        text: backend.hasRecorder && (page.group !== "done" || !backend.recorderReached) ? backend.recorderInfo
            : page.group === "planned" ? "Zapframe has to be open, and the device awake, when these start."
            : page.group === "series" ? "New episodes are scheduled whenever the guide is loaded."
            : "Kept " + (backend.hasRecorder ? "by " + backend.recorderInfo : "in " + backend.recordingsFolder)
        color: backend.hasRecorder && !backend.recorderReached ? Theme.error : Theme.dim; font.pixelSize: 16
    }
    ListView {
        id: list
        focus: true
        anchors { left: parent.left; top: summary.bottom; topMargin: 12; bottom: parent.bottom }
        width: 610; spacing: 8; clip: true
        model: page.shown.length
        boundsBehavior: Flickable.StopAtBounds
        highlightMoveDuration: 80
        preferredHighlightBegin: 170; preferredHighlightEnd: height - 170
        highlightRangeMode: ListView.ApplyRange
        onCountChanged: if (currentIndex >= count) currentIndex = Math.max(0, count - 1)
        delegate: Rectangle {
            id: item
            required property int index
            readonly property var r: page.shown[index] ?? ({})
            width: ListView.view.width; height: 84; radius: 22
            color: r.id === page.playing ? Theme.secondary : Theme.high
            border { width: ListView.isCurrentItem && list.activeFocus ? 3 : 0; color: Theme.primary }
            Column {
                anchors { left: parent.left; leftMargin: 22; right: dot.left; rightMargin: 10; verticalCenter: parent.verticalCenter }
                spacing: 6
                Label { width: parent.width; text: item.r.title ?? ""; font { pixelSize: 20; weight: Font.Medium } }
                Label {
                    width: parent.width; font.pixelSize: 16
                    color: item.r.state === "failed" || (item.r.problem && item.r.state !== "done") ? Theme.error : item.r.state === "running" ? Theme.primary : Theme.dim
                    text: {
                        page.tick
                        if (page.group === "series") return (item.r.onlyNew ? "New episodes" : "Every episode") + (item.r.name ? " on " + item.r.num + " " + item.r.name : "") + "  ·  " + (item.r.planned || "none") + " scheduled"
                        if (page.group === "planned") return [Theme.when(item.r), item.r.num + " " + item.r.name, item.r.subtitle].filter(t => t).join("  ·  ")
                        return [page.state(item.r) || Theme.day(item.r.start), item.r.subtitle, item.r.size ? page.bytes(item.r.size) : ""].filter(t => t).join("  ·  ")
                    }
                }
            }
            Rectangle {
                id: dot
                anchors { right: parent.right; rightMargin: 22; verticalCenter: parent.verticalCenter }
                visible: item.r.state === "running"; width: visible ? 16 : 0; height: 16; radius: 8; color: Theme.recording
            }
            Hover { }
            TapHandler { onTapped: { list.currentIndex = item.index; list.forceActiveFocus(); list.take() } }
            TapHandler { enabled: desktop.active; acceptedButtons: Qt.RightButton; onTapped: { list.currentIndex = item.index; list.forceActiveFocus(); page.options(item.r) } }
        }
        function take() { if (page.playable && page.one.state === "done") page.play(page.one.id, false); else page.options(page.one) }
        Keys.onPressed: e => {
            e.accepted = true
            if (Theme.isOk(e)) { if (!e.isAutoRepeat) take() }
            else if (e.key === Qt.Key_F || e.key === Qt.Key_Delete) { if (!e.isAutoRepeat) page.options(page.one) }
            else if (e.key === Qt.Key_Left) page.leaveLeft()
            else if (e.key === Qt.Key_Up && currentIndex <= 0) { if (!e.isAutoRepeat) chips.forceActiveFocus() }
            else if (e.key === Qt.Key_PageDown) currentIndex = Math.min(count - 1, currentIndex + 6)
            else if (e.key === Qt.Key_PageUp) currentIndex = Math.max(0, currentIndex - 6)
            else if (e.key === Qt.Key_Home) currentIndex = 0
            else if (e.key === Qt.Key_End) currentIndex = count - 1
            else e.accepted = false
        }
        Label {
            anchors.centerIn: parent
            width: parent.width - 80; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
            visible: !list.count
            text: page.group === "done" ? "Nothing recorded yet. Choose a programme in the guide, or Record in the options while you watch."
                : page.group === "planned" ? "Nothing scheduled. Choose a later programme in the guide to record it." : "No series."
            color: Theme.dim; font.pixelSize: 20; lineHeight: 1.3
        }
    }
    ScrollHandle { view: list }
    Rectangle {
        anchors { left: list.right; leftMargin: 16; right: parent.right; top: list.top; bottom: parent.bottom }
        radius: 28; color: Theme.low; clip: true
        visible: !!page.one && page.group !== "series"
        Column {
            anchors { fill: parent; margins: 24 }
            spacing: 10
            Image {
                visible: status === Image.Ready
                width: parent.width; height: 170; fillMode: Image.PreserveAspectFit; horizontalAlignment: Image.AlignLeft
                source: page.visible && page.group !== "series" ? page.one?.image ?? "" : ""; sourceSize.height: 340
            }
            Label { width: parent.width; wrapMode: Text.WordWrap; maximumLineCount: 3; text: page.one?.title ?? ""; font { pixelSize: 26; weight: Font.Medium } }
            Label {
                width: parent.width; wrapMode: Text.WordWrap; color: Theme.primary; font.pixelSize: 17; lineHeight: 1.2
                text: page.one ? Theme.day(page.one.start) + ", " + Theme.span(page.one) + "\n" + page.one.num + "  " + page.one.name
                    + (page.one.began && page.one.ended ? "\n" + page.length(page.one.ended - page.one.began) + ", " + page.bytes(page.one.size) : "")
                    + (page.one.breaks.length ? "\n" + page.one.breaks.length + (page.one.breaks.length === 1 ? " commercial break marked" : " commercial breaks marked") : "") : ""
            }
            Label { width: parent.width; wrapMode: Text.WordWrap; visible: text; text: page.one?.problem ?? ""; color: Theme.error; font.pixelSize: 17 }
            Label {
                width: parent.width; wrapMode: Text.WordWrap; visible: text; maximumLineCount: 7
                text: [page.one?.subtitle, page.one?.desc].filter(t => t).join("\n")
                color: Theme.dim; font.pixelSize: 17; lineHeight: 1.15
            }
        }
    }
}
