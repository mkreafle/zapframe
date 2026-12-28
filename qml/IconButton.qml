import QtQuick
import Zapframe

// Small round button for the mouse
Rectangle {
    id: button
    property alias icon: icon.name
    signal clicked
    width: 40; height: 40; radius: 20; color: "transparent"
    Icon { id: icon; anchors.centerIn: parent; size: 26; color: Theme.dim }
    Hover { }
    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: button.clicked() }
}
