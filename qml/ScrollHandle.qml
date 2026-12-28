import QtQuick
import Zapframe

// Draggable position marker at the right edge of a list
Item {
    id: bar
    required property ListView view
    readonly property real room: height - thumb.height
    anchors { top: view.top; bottom: view.bottom; left: view.right }
    width: 14
    visible: desktop.active && view.visibleArea.heightRatio < 1
    function follow(y) {
        const at = Math.max(0, Math.min(1, (y - thumb.height / 2) / room))
        view.contentY = view.originY + at * (view.contentHeight - view.height)
    }
    Rectangle {
        id: thumb
        anchors.horizontalCenter: parent.horizontalCenter
        width: area.containsMouse || area.pressed ? 8 : 4; radius: 4
        height: Math.max(40, bar.height * bar.view.visibleArea.heightRatio)
        y: bar.room * Math.max(0, Math.min(1, bar.view.visibleArea.yPosition / (1 - bar.view.visibleArea.heightRatio)))
        color: area.pressed ? Theme.primary : Theme.outline
    }
    MouseArea {
        id: area
        anchors.fill: parent; hoverEnabled: true; preventStealing: true
        onPressed: e => bar.follow(e.y)
        onPositionChanged: e => { if (pressed) bar.follow(e.y) }
    }
}
