import QtQuick
import Zapper

FocusScope {
    id: browse
    property int currentId // channel playing now
    property string category: ""
    property string search: ""
    property int tick
    property Item keyboard
    signal picked(int id)
    signal leaveLeft

    readonly property int sourceAt: backend.sources.findIndex(s => s.id === backend.source)
    readonly property var groups: (backend.sources.length > 1 && sourceAt >= 0
        ? [{ id: "source", name: backend.sources[sourceAt].name, icon: "swap" }] : []).concat([
        { id: "", name: "All" }, { id: "favourites", name: "Favourites", icon: "star" },
        { id: "recent", name: "Recent", icon: "history" }],
        backend.categories, [{ id: "search", name: search || "Search", icon: "search" }])
    readonly property int selectedId: { backend.channels.count; return backend.channels.idAt(list.currentIndex) }
    property int hoveredId: 0 // the mouse previews a channel without selecting it
    readonly property var info: { tick; backend.guideRevision; return backend.channel(hoveredId || selectedId) }

    function setCategory(id) {
        category = id
        backend.setFilter(id === "search" ? "" : id, id === "search" ? search : "")
        chips.sync()
        list.currentIndex = Math.max(0, backend.channels.rowOf(currentId))
        list.positionViewAtIndex(list.currentIndex, ListView.Center)
    }
    function stepCategory(by) {
        // Search needs typing and the source reloads everything, so neither is a stop here.
        const stops = groups.filter(g => g.id !== "search" && g.id !== "source"), n = stops.length
        setCategory(stops[(Math.max(0, stops.findIndex(g => g.id === category)) + by + n) % n].id)
        focusContent()
    }
    function open() {
        const row = backend.channels.rowOf(currentId)
        if (row >= 0) list.currentIndex = row
        list.positionViewAtIndex(list.currentIndex, ListView.Center)
    }
    function focusContent() { if (list.count) list.forceActiveFocus(); else chips.forceActiveFocus() }
    function startSearch() {
        keyboard.open("Search channels", search, false, text => { search = text; setCategory("search") }, () => {
            if (!search) setCategory("")
            focusContent()
        })
    }

    Keys.onPressed: e => {
        e.accepted = true
        if (e.key === Qt.Key_BracketLeft) stepCategory(-1)
        else if (e.key === Qt.Key_BracketRight) stepCategory(1)
        else if (e.key === Qt.Key_Slash) startSearch()
        else e.accepted = false
    }

    ListView {
        id: chips
        width: parent.width; height: 48
        orientation: ListView.Horizontal; spacing: 10; clip: true
        model: browse.groups
        highlightMoveDuration: 80
        boundsBehavior: Flickable.StopAtBounds
        delegate: Chip {
            required property var modelData
            required property int index
            text: modelData.name; icon: modelData.icon ?? ""
            selected: browse.category === modelData.id
            focused: ListView.isCurrentItem && chips.activeFocus
            onTapped: { chips.currentIndex = index; chips.activate() }
        }
        WheelHandler {
            enabled: desktop.active
            onWheel: e => chips.contentX = Math.max(chips.originX, Math.min(chips.originX + Math.max(0, chips.contentWidth - chips.width), chips.contentX - e.angleDelta.y))
        }
        // A new set of chips resets the position, and the source chip may shift the others along.
        function sync() { currentIndex = Math.max(0, browse.groups.findIndex(g => g.id === browse.category)) }
        onModelChanged: Qt.callLater(sync)
        onActiveFocusChanged: if (activeFocus) sync()
        function activate() {
            const id = browse.groups[currentIndex].id
            if (id === "search") browse.startSearch()
            else if (id === "source") backend.source = backend.sources[(browse.sourceAt + 1) % backend.sources.length].id
            else { browse.setCategory(id); browse.focusContent() }
        }
        Keys.onPressed: e => {
            e.accepted = true
            if (Theme.isOk(e)) { if (!e.isAutoRepeat) activate() }
            else if (e.key === Qt.Key_Left && currentIndex === 0) browse.leaveLeft()
            else if (e.key === Qt.Key_Down) browse.focusContent()
            else e.accepted = false // the ListView moves left and right by itself
        }
    }
    Label {
        id: summary
        anchors { top: chips.bottom; topMargin: 10 }
        text: list.count + (list.count === 1 ? " channel" : " channels") + " · " + (backend.guideStatus || "No guide yet")
        color: Theme.dim; font.pixelSize: 16
    }

    ListView {
        id: list
        focus: true
        anchors { left: parent.left; top: summary.bottom; topMargin: 12; bottom: parent.bottom }
        width: 610; spacing: 8; clip: true
        model: backend.channels
        boundsBehavior: Flickable.StopAtBounds
        highlightMoveDuration: 80
        preferredHighlightBegin: 170; preferredHighlightEnd: height - 170
        highlightRangeMode: ListView.ApplyRange
        reuseItems: true
        delegate: Rectangle {
            id: item
            required property int index
            required property int channelId
            required property string num
            required property string name
            required property string logo
            required property bool favourite
            required property string now
            required property double nowStart
            required property double nowStop
            required property string next
            required property double nextStart
            readonly property bool playing: channelId === browse.currentId
            width: ListView.view.width; height: 84; radius: 22
            color: playing ? Theme.secondary : Theme.high
            border { width: ListView.isCurrentItem && list.activeFocus ? 3 : 0; color: Theme.primary }
            Rectangle {
                id: art
                x: 12; anchors.verticalCenter: parent.verticalCenter
                width: 84; height: 60; radius: 12; color: Theme.surface
                Logo { anchors { fill: parent; margins: 6 } source: item.logo; number: item.num }
            }
            Column {
                anchors { left: art.right; leftMargin: 16; right: badges.left; rightMargin: 10; verticalCenter: parent.verticalCenter }
                spacing: 4
                Label { width: parent.width; text: item.num + "  " + item.name; color: item.playing ? Theme.secondaryInk : Theme.text; font { pixelSize: 20; weight: Font.Medium } }
                Label { width: parent.width; text: item.now || (item.next ? Theme.clock(item.nextStart) + "  " + item.next : "No guide information"); color: Theme.dim; font.pixelSize: 16 }
                Rectangle {
                    visible: item.now; width: parent.width; height: 4; radius: 2; color: Theme.outlineVariant
                    Rectangle { width: { browse.tick; return parent.width * Theme.progress(item.nowStart, item.nowStop) } height: 4; radius: 2; color: Theme.primary }
                }
            }
            Hover {
                id: hover
                onHoveredChanged: if (hovered) browse.hoveredId = item.channelId; else if (browse.hoveredId === item.channelId) browse.hoveredId = 0
            }
            Row {
                id: badges
                anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
                spacing: 6
                Icon {
                    visible: item.favourite || hover.hovered; name: item.favourite ? "star_fill1" : "star"; size: 22; color: Theme.dim
                    MouseArea { anchors { fill: parent; margins: -10 } enabled: desktop.active; onClicked: backend.toggleFavourite(item.channelId) }
                }
                Icon { visible: item.playing; name: "play_arrow_fill1"; size: 24; color: Theme.primary }
            }
            TapHandler { onTapped: { list.currentIndex = index; list.forceActiveFocus(); browse.picked(channelId) } }
            TapHandler { enabled: desktop.active; acceptedButtons: Qt.RightButton; onTapped: backend.toggleFavourite(channelId) }
        }
        Keys.onPressed: e => {
            e.accepted = true
            if (Theme.isOk(e)) { if (!e.isAutoRepeat && count) browse.picked(browse.selectedId) }
            else if (e.key === Qt.Key_Left) browse.leaveLeft()
            else if (e.key === Qt.Key_Up && currentIndex <= 0) { if (!e.isAutoRepeat) chips.forceActiveFocus() }
            else if (e.key === Qt.Key_F) {
                if (e.isAutoRepeat || !count) return
                const row = currentIndex
                backend.toggleFavourite(browse.selectedId)
                currentIndex = Math.min(row, count - 1)
                if (!count) chips.forceActiveFocus()
            }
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
            text: backend.busy ? "Loading channels…"
                : backend.error ? backend.error + "\nUse Refresh in Settings to try again."
                : browse.category === "favourites" ? "No favourites yet. Press " + (gamepad.inUse ? (gamepad.words.X ?? "X") + " on" : desktop.active ? "F or right-click on" : "F on") + " a channel to add it."
                : browse.category === "recent" ? "Channels you watch will show up here."
                : "No channels match."
            color: Theme.dim; font.pixelSize: 20; lineHeight: 1.3
        }
    }

    ScrollHandle { view: list }
    Rectangle {
        anchors { left: list.right; leftMargin: 16; right: parent.right; top: list.top; bottom: parent.bottom }
        radius: 28; color: Theme.low; clip: true
        visible: list.count
        Column {
            anchors { fill: parent; margins: 24 }
            spacing: 10
            Logo { width: 96; height: 72; source: browse.info.logo ?? ""; number: browse.info.num ?? "" }
            Label { width: parent.width; wrapMode: Text.WordWrap; maximumLineCount: 3; text: browse.info.now?.title ?? browse.info.name ?? ""; font { pixelSize: 26; weight: Font.Medium } }
            Label { visible: text; text: Theme.span(browse.info.now); color: Theme.primary; font.pixelSize: 17 }
            Label {
                width: parent.width; wrapMode: Text.WordWrap; visible: text; maximumLineCount: 5
                text: [browse.info.now?.subtitle, browse.info.now?.desc].filter(t => t).join("\n")
                color: Theme.dim; font.pixelSize: 17; lineHeight: 1.15
            }
            Label { visible: browse.info.upcoming?.length ?? 0; topPadding: 8; text: "Coming up"; color: Theme.primary; font { pixelSize: 17; weight: Font.Medium } }
            Repeater {
                model: (browse.info.upcoming ?? []).slice(0, 4)
                Row {
                    required property var modelData
                    width: parent.width; spacing: 12
                    Label { width: 76; text: Theme.clock(modelData.start); color: Theme.dim; font.pixelSize: 16 }
                    Label { width: parent.width - 88; text: modelData.title; font.pixelSize: 17 }
                }
            }
        }
    }
}
