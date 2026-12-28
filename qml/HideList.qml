import QtQuick
import Zapframe

// Every channel of this source with a switch, to leave the ones nobody watches out of the lists.
FocusScope {
    id: page
    signal done
    property var all: []
    function open(id) {
        all = backend.allChannels()
        list.currentIndex = Math.max(0, all.findIndex(c => c.id === id))
        list.positionViewAtIndex(list.currentIndex, ListView.Center)
        list.forceActiveFocus()
    }
    Column {
        id: head
        spacing: 6
        Label { text: "Hide Channels"; font { pixelSize: 28; weight: Font.Medium } }
        Label { text: { return backend.hiddenCount ? backend.hiddenCount + " of " + page.all.length + " hidden. They are left out of the lists, the guide and the search." : "Turn off the channels you don't watch." } color: Theme.dim; font.pixelSize: 17 }
    }
    ListView {
        id: list
        focus: true
        anchors { left: parent.left; right: parent.right; rightMargin: 14; top: head.bottom; topMargin: 14; bottom: parent.bottom }
        spacing: 6; clip: true
        model: page.all.length
        boundsBehavior: Flickable.StopAtBounds
        highlightMoveDuration: 80
        preferredHighlightBegin: 150; preferredHighlightEnd: height - 150
        highlightRangeMode: ListView.ApplyRange
        delegate: Rectangle {
            id: item
            required property int index
            readonly property var channel: page.all[index]
            readonly property bool on: { backend.hiddenCount; return !backend.isHidden(channel.id) }
            width: ListView.view.width; height: 60; radius: 18; color: Theme.high
            border { width: ListView.isCurrentItem && list.activeFocus ? 3 : 0; color: Theme.primary }
            Logo { x: 14; anchors.verticalCenter: parent.verticalCenter; width: 60; height: 42; source: item.channel.logo; number: item.channel.num; opacity: item.on ? 1 : 0.4 }
            Label {
                anchors { left: parent.left; leftMargin: 92; right: knob.left; rightMargin: 16; verticalCenter: parent.verticalCenter }
                text: item.channel.num + "  " + item.channel.name; font { pixelSize: 20; weight: Font.Medium }
                color: item.on ? Theme.text : Theme.outline
            }
            Rectangle {
                id: knob
                anchors { right: parent.right; rightMargin: 18; verticalCenter: parent.verticalCenter }
                width: 56; height: 32; radius: 16; color: item.on ? Theme.primary : Theme.highest
                border { width: item.on ? 0 : 2; color: Theme.outline }
                Rectangle { anchors.verticalCenter: parent.verticalCenter; x: item.on ? 28 : 8; width: item.on ? 24 : 16; height: width; radius: width / 2; color: item.on ? Theme.primaryInk : Theme.outline }
            }
            Hover { }
            TapHandler { onTapped: { list.currentIndex = item.index; list.forceActiveFocus(); backend.toggleHidden(item.channel.id) } }
        }
        Keys.onPressed: e => {
            e.accepted = true
            if (Theme.isOk(e)) { if (!e.isAutoRepeat && count) backend.toggleHidden(page.all[currentIndex].id) }
            else if (Theme.isBack(e)) { if (!e.isAutoRepeat) page.done() }
            else if (e.key === Qt.Key_F) { if (!e.isAutoRepeat) backend.showAllChannels() }
            else if (e.key === Qt.Key_PageDown || e.key === Qt.Key_BracketRight) currentIndex = Math.min(count - 1, currentIndex + 7)
            else if (e.key === Qt.Key_PageUp || e.key === Qt.Key_BracketLeft) currentIndex = Math.max(0, currentIndex - 7)
            else if (e.key === Qt.Key_Home) currentIndex = 0
            else if (e.key === Qt.Key_End) currentIndex = count - 1
            else e.accepted = e.key === Qt.Key_G || e.key === Qt.Key_Left || e.key === Qt.Key_Right
        }
    }
    ScrollHandle { view: list }
}
