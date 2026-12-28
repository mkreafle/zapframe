import QtQuick
import Zapframe

Rectangle {
    id: button
    property string text
    signal clicked
    width: 560; height: 60; radius: 30
    activeFocusOnTab: true
    color: activeFocus ? Theme.primary : Theme.secondary
    Label {
        anchors.centerIn: parent
        text: button.text
        color: button.activeFocus ? Theme.primaryInk : Theme.secondaryInk
        font { pixelSize: 21; weight: Font.Medium }
    }
    Keys.onPressed: e => { if (Theme.isOk(e) && !e.isAutoRepeat) { e.accepted = true; button.clicked() } }
    Hover { }
    TapHandler { onTapped: { button.forceActiveFocus(); button.clicked() } }
}
