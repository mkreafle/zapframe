import QtQuick
import Zapframe

FocusScope {
    id: guide
    property int currentId
    property int tick
    signal picked(int id)
    signal leaveLeft
    signal offered(int id, var programme) // what can be done with it

    readonly property int span: 7200 // seconds shown across the grid
    readonly property int nameWidth: 220
    readonly property real gridWidth: width - nameWidth
    property double from: 0
    property double cursor: 0 // moment the selection sits on
    readonly property double nowSecs: { tick; return Date.now() / 1000 }
    readonly property int selectedId: { backend.channels.count; return backend.channels.idAt(rows.currentIndex) }
    readonly property var selected: { backend.guideRevision; return backend.programmes(selectedId, cursor, cursor + 1)[0] }

    property Item under: null // the mouse is on this one
    readonly property var hovered: under?.modelData ?? null
    readonly property var shown: hovered ?? selected

    // What is on is watched; for what is still to come there are choices.
    readonly property bool later: !!selected && selected.start > nowSecs
    function pick(id, p) {
        if (p && p.start > Date.now() / 1000) offered(id, p)
        else picked(id)
    }

    function slot(t) { return Math.floor(t / 1800) * 1800 }
    function open() {
        cursor = Date.now() / 1000
        from = slot(cursor)
        rows.currentIndex = Math.max(0, backend.channels.rowOf(currentId))
        rows.positionViewAtIndex(rows.currentIndex, ListView.Center)
    }
    function focusContent() { rows.forceActiveFocus() }
    function toNow() { cursor = nowSecs; from = slot(cursor) }
    function moveTo(t) {
        cursor = Math.max(Date.now() / 1000, t)
        if (cursor >= from + span) from = slot(cursor) - span + 3600
        else if (cursor < from) from = slot(cursor)
    }

    Column {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 140; spacing: 6
        Label {
            width: parent.width
            text: guide.shown?.title ?? "No guide information"
            color: Theme.text; font { pixelSize: 28; weight: Font.Medium }
        }
        Label {
            text: Qt.formatDate(new Date((guide.hovered?.start ?? guide.cursor) * 1000), "dddd d MMMM") + (guide.shown ? "  ·  " + Theme.span(guide.shown) : "")
            color: Theme.primary; font.pixelSize: 18
        }
        Label {
            width: parent.width; wrapMode: Text.WordWrap; maximumLineCount: 2
            text: guide.shown ? [guide.shown.subtitle, guide.shown.desc].filter(t => t).join(" – ") : backend.guideStatus
            color: Theme.dim; font.pixelSize: 17
        }
    }
    Row { // for the mouse
        visible: desktop.active
        x: 30; y: 122; spacing: 4
        IconButton { icon: "chevron_left"; opacity: guide.from > guide.slot(guide.nowSecs) ? 1 : 0.3; onClicked: guide.moveTo(guide.cursor - guide.span) }
        IconButton { icon: "history"; onClicked: guide.toNow() }
        IconButton { icon: "chevron_right"; onClicked: guide.moveTo(guide.cursor + guide.span) }
    }
    Repeater { // half-hour marks
        model: 4
        Label {
            required property int index
            x: guide.nameWidth + guide.gridWidth * index / 4 + 8; y: 136
            text: Theme.clock(guide.from + index * 1800); color: Theme.dim; font.pixelSize: 16
        }
    }

    ListView {
        id: rows
        focus: true
        anchors { left: parent.left; right: parent.right; top: parent.top; topMargin: 164; bottom: parent.bottom }
        clip: true; spacing: 6
        model: backend.channels
        boundsBehavior: Flickable.StopAtBounds
        highlightMoveDuration: 80
        preferredHighlightBegin: 130; preferredHighlightEnd: height - 130
        highlightRangeMode: ListView.ApplyRange
        delegate: Item {
            id: row
            required property int index
            required property int channelId
            required property string num
            required property string name
            required property string logo
            readonly property bool current: ListView.isCurrentItem
            width: ListView.view.width; height: 62
            Rectangle {
                width: guide.nameWidth - 4; height: parent.height; radius: 14
                color: row.channelId === guide.currentId ? Theme.secondary : Theme.high
                Hover { }
                TapHandler { onTapped: { rows.currentIndex = row.index; guide.picked(row.channelId) } }
                Logo { id: rowLogo; x: 8; anchors.verticalCenter: parent.verticalCenter; width: 44; height: 44; source: row.logo; number: row.num }
                Label {
                    anchors { left: rowLogo.right; leftMargin: 10; right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                    text: row.num + "  " + row.name
                    wrapMode: Text.WordWrap; maximumLineCount: 2
                    color: Theme.text; font.pixelSize: 16
                }
            }
            Item {
                x: guide.nameWidth; width: guide.gridWidth; height: parent.height; clip: true
                Repeater {
                    model: { backend.guideRevision; return backend.programmes(row.channelId, guide.from, guide.from + guide.span) }
                    Rectangle {
                        required property var modelData
                        readonly property double begin: Math.max(modelData.start, guide.from)
                        readonly property double end: Math.min(modelData.stop, guide.from + guide.span)
                        readonly property bool chosen: row.current && modelData.start <= guide.cursor && guide.cursor < modelData.stop
                        readonly property bool airing: modelData.start <= guide.nowSecs && guide.nowSecs < modelData.stop
                        x: (begin - guide.from) / guide.span * guide.gridWidth
                        width: Math.max(2, (end - begin) / guide.span * guide.gridWidth - 4)
                        height: parent.height; radius: 14
                        color: chosen && rows.activeFocus ? Theme.primary : airing ? Theme.secondary : Theme.high
                        Label {
                            anchors { fill: parent; leftMargin: 10; rightMargin: 6 }
                            visible: parent.width > 30
                            verticalAlignment: Text.AlignVCenter
                            text: (modelData.start < guide.from ? "◂ " : "") + modelData.title
                            rightPadding: (bell.visible ? 22 : 0) + (dot.visible ? 18 : 0)
                            color: chosen && rows.activeFocus ? Theme.primaryInk : airing ? Theme.secondaryInk : Theme.dim; font.pixelSize: 17
                        }
                        Icon {
                            id: bell
                            visible: { backend.reminders; return parent.width > 50 && backend.hasReminder(backend.source, row.channelId, modelData.start) }
                            anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                            name: "notifications"; size: 20; color: chosen && rows.activeFocus ? Theme.primaryInk : Theme.primary
                        }
                        Rectangle {
                            id: dot
                            visible: { backend.recordings; return parent.width > 40 && !!backend.recordingAt(backend.source, row.channelId, modelData.start) }
                            anchors { right: parent.right; rightMargin: bell.visible ? 32 : 10; verticalCenter: parent.verticalCenter }
                            width: 12; height: 12; radius: 6; color: Theme.recording
                        }
                        TapHandler { enabled: desktop.active; acceptedButtons: Qt.RightButton; onTapped: { rows.currentIndex = row.index; guide.cursor = Math.max(begin, guide.nowSecs); guide.offered(row.channelId, modelData) } }
                        Hover {
                            onHoveredChanged: if (hovered) guide.under = parent; else if (guide.under === parent) guide.under = null
                        }
                        TapHandler { onTapped: { rows.currentIndex = row.index; guide.cursor = Math.max(begin, guide.nowSecs); guide.pick(row.channelId, modelData) } }
                    }
                }
            }
        }
        Keys.onPressed: e => {
            e.accepted = true
            const p = guide.selected
            if (Theme.isOk(e)) { if (!e.isAutoRepeat && count) guide.pick(guide.selectedId, p) }
            else if (e.key === Qt.Key_Right) guide.moveTo(p ? p.stop : guide.cursor + 1800)
            else if (e.key === Qt.Key_Left) {
                // Nothing earlier than now to show, so Left goes to the rail.
                if ((p ? p.start : guide.cursor) <= guide.nowSecs) { if (!e.isAutoRepeat) guide.leaveLeft() }
                else guide.moveTo(p ? p.start - 1 : guide.cursor - 1800)
            }
            else if (e.key === Qt.Key_BracketRight) guide.moveTo(guide.cursor + guide.span)
            else if (e.key === Qt.Key_BracketLeft) guide.moveTo(guide.cursor - guide.span)
            else if (e.key === Qt.Key_PageDown) currentIndex = Math.min(count - 1, currentIndex + 7)
            else if (e.key === Qt.Key_PageUp) currentIndex = Math.max(0, currentIndex - 7)
            else if (e.key === Qt.Key_Home) guide.toNow()
            else if (e.key === Qt.Key_F) { if (!e.isAutoRepeat && count) guide.offered(guide.selectedId, p ?? null) }
            else e.accepted = false
        }
    }
    ScrollHandle { view: rows }
    Rectangle { // the present moment
        visible: guide.nowSecs >= guide.from && guide.nowSecs < guide.from + guide.span
        x: guide.nameWidth + (guide.nowSecs - guide.from) / guide.span * guide.gridWidth
        y: rows.y; width: 2; height: rows.height; color: Theme.primary; opacity: 0.55
    }
}
