import QtQuick
import Zapframe

// Navigation rail. Up and Down switch page, Right goes into it. Quit only acts when it is pressed.
FocusScope {
    id: rail
    property string page
    property bool canWatch
    signal chosen(string page)
    signal entered
    signal quit
    property bool atQuit: false
    onActiveFocusChanged: atQuit = false
    readonly property var pages: [
        { id: "browse", name: "Channels", icon: "live_tv" },
        { id: "guide", name: "Guide", icon: "calendar_view_day" },
        { id: "recordings", name: "Recordings", icon: "record" },
        { id: "settings", name: "Settings", icon: "settings" }]
    width: 124

    Keys.onPressed: e => {
        const at = pages.findIndex(p => p.id === page)
        e.accepted = true
        if (atQuit) {
            if (Theme.isOk(e)) { if (!e.isAutoRepeat) rail.quit() }
            else if (e.key === Qt.Key_Up) atQuit = false
            else if (e.key === Qt.Key_Right) rail.entered()
            else if (e.key === Qt.Key_Escape && canWatch) rail.chosen("watch")
            else e.accepted = e.key === Qt.Key_Down || e.key === Qt.Key_Left
        }
        else if ((e.key === Qt.Key_Down && at === pages.length - 1) || (e.key === Qt.Key_Up && at === 0)) { if (!e.isAutoRepeat) atQuit = true }
        else if (e.key === Qt.Key_Down) rail.chosen(pages[at + 1].id)
        else if (e.key === Qt.Key_Up && at > 0) rail.chosen(pages[at - 1].id)
        else if (e.key === Qt.Key_Right || Theme.isOk(e)) rail.entered()
        else if (e.key === Qt.Key_Escape && canWatch) rail.chosen("watch")
        else e.accepted = e.key === Qt.Key_Up || e.key === Qt.Key_Down || e.key === Qt.Key_Left
    }
    component Entry: Item {
        id: entry
        property string name
        property string icon
        property bool selected
        signal tapped
        width: rail.width; height: 88
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            y: 6; width: 76; height: 44; radius: 22
            color: entry.selected ? Theme.secondary : "transparent"
            border { width: entry.selected && rail.activeFocus ? 3 : 0; color: Theme.primary }
            Icon { anchors.centerIn: parent; size: 28; name: entry.icon + (entry.selected ? "_fill1" : ""); color: entry.selected ? Theme.secondaryInk : Theme.dim }
        }
        Label { anchors.horizontalCenter: parent.horizontalCenter; y: 56; text: entry.name; color: entry.selected ? Theme.text : Theme.dim; font { pixelSize: 17; weight: Font.Medium } }
        Hover { radius: 20 }
        TapHandler { onTapped: entry.tapped() }
    }
    Column {
        y: 24
        Repeater {
            model: rail.pages
            Entry {
                required property var modelData
                name: modelData.name; icon: modelData.icon; selected: rail.page === modelData.id && !rail.atQuit
                onTapped: { rail.chosen(modelData.id); rail.entered() }
            }
        }
        Entry { name: "Quit"; icon: "power"; selected: rail.atQuit; onTapped: rail.quit() }
    }
    Entry {
        anchors { bottom: parent.bottom; bottomMargin: 12 }
        visible: rail.canWatch; name: "Back to TV"; icon: "tv"
        onTapped: rail.chosen("watch")
    }
}
