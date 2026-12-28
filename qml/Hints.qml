import QtQuick
import Zapframe

// Button legend. Each entry is [controller button, keyboard key, meaning, keys]. With a mouse they are
// buttons that press the key; where there are two, the left half is the first.
Row {
    id: hints
    property var entries: []
    spacing: 20
    Repeater {
        model: hints.entries
        Row {
            id: hint
            required property var modelData
            spacing: 8
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(26, glyph.implicitWidth + 14); height: 26; radius: 13
                color: Theme.highest
                Hover { visible: desktop.active }
                TapHandler {
                    enabled: desktop.active
                    onTapped: p => { const k = hint.modelData[3]; gamepad.tap(k[k.length > 1 && p.position.x > parent.width / 2 ? 1 : 0]) }
                }
                readonly property string label: gamepad.inUse ? modelData[0].split(" ").map(b => gamepad.glyphs[b] ?? b).join(" ") : modelData[1]
                readonly property bool drawn: label.startsWith("ps_")
                Label { id: glyph; anchors.centerIn: parent; visible: !parent.drawn; text: parent.drawn ? "" : parent.label; font { pixelSize: 14; weight: Font.DemiBold } }
                Icon { anchors.centerIn: parent; visible: parent.drawn; name: parent.drawn ? parent.label : ""; size: 18 }
            }
            Label { anchors.verticalCenter: parent.verticalCenter; text: modelData[2]; color: Theme.dim; font.pixelSize: 16
                TapHandler { enabled: desktop.active; onTapped: gamepad.tap(hint.modelData[3][hint.modelData[3].length - 1]) } }
        }
    }
}
