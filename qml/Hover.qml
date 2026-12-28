import QtQuick
import Zapframe

// Lights up what it covers while the mouse is on it. Clicks pass through.
Rectangle {
    property alias hovered: handler.hovered
    anchors.fill: parent
    radius: parent.radius ?? 0
    color: handler.hovered ? "#16ffffff" : "transparent"
    HoverHandler { id: handler; enabled: desktop.active; cursorShape: Qt.PointingHandCursor }
}
