import QtQuick
import Zapframe

// What can be done with something: a title and a few actions over whatever is on screen.
FocusScope {
    id: sheet
    property var entry: null // title, text, items: name, note, run (a function)
    property Item before: null
    visible: !!entry
    z: 40
    function ask(title, text, items) {
        if (!items.length) return
        if (!entry) before = Window.activeFocusItem
        entry = { title: title, text: text, items: items }
        list.currentIndex = 0
        list.forceActiveFocus()
    }
    function close() {
        if (!entry) return
        entry = null
        if (before) before.forceActiveFocus()
        before = null
    }
    function take(index) {
        const item = entry.items[index]
        close()
        item.run()
    }
    Rectangle { anchors.fill: parent; color: "#80000000" }
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onClicked: sheet.close(); onWheel: e => e.accepted = true }
    Rectangle {
        anchors.centerIn: parent
        width: 620; height: words.height + list.height + 66; radius: 32; color: "#fa1d2024"
        border { width: 1; color: Theme.outlineVariant }
        MouseArea { anchors.fill: parent }
        Column {
            id: words
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 26 }
            spacing: 4
            Label { width: parent.width; text: sheet.entry?.title ?? ""; font { pixelSize: 25; weight: Font.Medium } }
            Label { width: parent.width; visible: text; text: sheet.entry?.text ?? ""; color: Theme.primary; font.pixelSize: 17 }
        }
        ListView {
            id: list
            focus: true
            anchors { left: parent.left; right: parent.right; top: words.bottom; topMargin: 16; leftMargin: 18; rightMargin: 18 }
            height: contentHeight; interactive: false; keyNavigationEnabled: true; spacing: 6
            model: sheet.entry?.items ?? []
            delegate: Rectangle {
                id: item
                required property var modelData
                required property int index
                readonly property bool current: ListView.isCurrentItem
                width: ListView.view.width; height: modelData.note ? 72 : 56; radius: 28
                color: current ? Theme.primary : Theme.secondary
                Column {
                    anchors { left: parent.left; right: parent.right; leftMargin: 24; rightMargin: 24; verticalCenter: parent.verticalCenter }
                    spacing: 2
                    Label { width: parent.width; text: item.modelData.name; color: item.current ? Theme.primaryInk : Theme.secondaryInk; font { pixelSize: 20; weight: Font.Medium } }
                    Label { width: parent.width; visible: text; text: item.modelData.note ?? ""; color: item.current ? Theme.primaryInk : Theme.dim; font.pixelSize: 15 }
                }
                Hover { onHoveredChanged: if (hovered) list.currentIndex = item.index }
                TapHandler { onTapped: sheet.take(item.index) }
            }
            Keys.onPressed: e => {
                if (e.key === Qt.Key_Up || e.key === Qt.Key_Down) { e.accepted = false; return }
                e.accepted = true
                if (e.isAutoRepeat) return
                if (Theme.isOk(e)) sheet.take(currentIndex)
                else if (Theme.isBack(e)) sheet.close()
            }
        }
    }
}
