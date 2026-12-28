import QtQuick
import Zapframe

// Channel logo, falling back to the channel number while loading or when there is none.
Item {
    id: logo
    property string source
    property string number
    Image {
        id: image
        anchors.fill: parent
        source: logo.source
        asynchronous: true
        fillMode: Image.PreserveAspectFit
        sourceSize: Qt.size(192, 192)
        mipmap: true
        visible: status === Image.Ready
    }
    Text {
        anchors.centerIn: parent
        visible: !image.visible
        text: logo.number
        color: Theme.dim
        font { pixelSize: logo.height * 0.4; bold: true }
    }
}
