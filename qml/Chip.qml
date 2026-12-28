import QtQuick
import Zapframe

Rectangle {
    id: chip
    property string text
    property string icon
    property bool selected
    property bool focused
    signal tapped
    width: content.width + 36; height: 48; radius: 14
    color: selected ? Theme.secondary : "transparent"
    border { width: focused ? 3 : selected ? 0 : 1; color: focused ? Theme.primary : Theme.outline }
    Row {
        id: content
        anchors.centerIn: parent
        spacing: 8
        Icon { visible: name; name: chip.selected && !chip.icon ? "check" : chip.icon; size: 22; color: label.color; anchors.verticalCenter: parent.verticalCenter }
        Label { id: label; text: chip.text; color: chip.selected ? Theme.secondaryInk : Theme.dim; font.weight: Font.Medium }
    }
    Hover { }
    TapHandler { onTapped: chip.tapped() }
}
