import QtQuick
import Zapper

// Button legend. Each entry is [controller button, keyboard key, meaning].
Row {
    id: hints
    property var entries: []
    spacing: 20
    Repeater {
        model: hints.entries
        Row {
            required property var modelData
            spacing: 8
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(26, glyph.implicitWidth + 14); height: 26; radius: 13
                color: Theme.highest
                Label { id: glyph; anchors.centerIn: parent; text: gamepad.inUse ? modelData[0] : modelData[1]; font { pixelSize: 14; weight: Font.DemiBold } }
            }
            Label { anchors.verticalCenter: parent.verticalCenter; text: modelData[2]; color: Theme.dim; font.pixelSize: 16 }
        }
    }
}
