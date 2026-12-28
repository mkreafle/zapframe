import QtQuick
import Zapframe

Row {
    id: control
    readonly property real level: backend.muted ? 0 : backend.volume / 100
    spacing: 6
    IconButton { icon: control.level ? "volume_up" : "volume_off"; onClicked: backend.muted = !backend.muted }
    Item {
        width: 130; height: 40
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width; height: 6; radius: 3; color: Theme.outlineVariant
            Rectangle { width: parent.width * control.level; height: 6; radius: 3; color: Theme.primary }
        }
        Rectangle { anchors.verticalCenter: parent.verticalCenter; x: parent.width * control.level - 8; width: 16; height: 16; radius: 8; color: Theme.primary }
        MouseArea {
            anchors { fill: parent; leftMargin: -8; rightMargin: -8 }
            cursorShape: Qt.PointingHandCursor; preventStealing: true
            function pick(x) { backend.volume = Math.round(100 * Math.max(0, Math.min(1, (x - 8) / (width - 16)))) }
            onPressed: e => pick(e.x)
            onPositionChanged: e => pick(e.x)
        }
    }
}
