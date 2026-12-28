import QtQuick
import Zapframe

// Text field. Typing works directly; A or a tap asks for the on-screen keyboard.
FocusScope {
    id: field
    property string label
    property string placeholder
    property bool secret
    property alias text: input.text
    signal keyboardRequested
    signal submitted
    width: 560; height: 82
    Text { text: field.label; color: field.activeFocus ? Theme.primary : Theme.dim; font.pixelSize: 16 }
    Rectangle {
        y: 26; width: parent.width; height: 52; radius: 26
        color: Theme.high
        border { width: field.activeFocus ? 3 : 0; color: Theme.primary }
        TextInput {
            id: input
            anchors { fill: parent; leftMargin: 22; rightMargin: 22 }
            focus: true
            verticalAlignment: TextInput.AlignVCenter
            clip: true
            color: Theme.text
            font.pixelSize: 20
            echoMode: field.secret ? TextInput.Password : TextInput.Normal
            inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
            Keys.onPressed: e => {
                if (e.key === Qt.Key_Select) { e.accepted = true; field.keyboardRequested() }
                else if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter) { e.accepted = true; field.submitted() }
            }
        }
        Text {
            anchors { left: parent.left; leftMargin: 22; verticalCenter: parent.verticalCenter }
            visible: !input.text
            text: field.placeholder; color: Theme.dim; opacity: 0.6; font.pixelSize: 20
        }
        TapHandler { onTapped: { field.forceActiveFocus(); if (!desktop.active || gamepad.inUse) field.keyboardRequested() } }
    }
}
