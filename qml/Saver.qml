import QtQuick
import Zapframe

// Protects the screen from burn-in: black, with a dim clock that keeps moving.
Rectangle {
    id: saver
    property bool active: false
    property string message
    property int tick: 0
    color: "black"
    HoverHandler { enabled: saver.active && desktop.active; cursorShape: Qt.BlankCursor }
    opacity: active ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: saver.active ? 1200 : 150 } }
    onActiveChanged: if (active) drift()

    function drift() {
        words.x = 40 + Math.random() * Math.max(0, width - words.width - 80)
        words.y = 40 + Math.random() * Math.max(0, height - words.height - 80)
    }
    SequentialAnimation {
        running: saver.active; loops: Animation.Infinite
        NumberAnimation { target: words; property: "opacity"; to: 0.35; duration: 1500 }
        PauseAnimation { duration: 12000 }
        NumberAnimation { target: words; property: "opacity"; to: 0; duration: 1500 }
        ScriptAction { script: saver.drift() }
    }
    Column {
        id: words
        opacity: 0; spacing: 6
        Label { text: { saver.tick; return Theme.clock(Date.now() / 1000) } font { pixelSize: 44; weight: Font.Medium } }
        Label { text: saver.message; visible: text; font.pixelSize: 20 }
    }
}
