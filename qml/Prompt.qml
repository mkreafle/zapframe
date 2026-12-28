import QtQuick
import Zapframe

// A question over whatever is on screen. They wait in line, and each goes away by itself after a while.
FocusScope {
    id: prompt
    property var queue: [] // title, text, yes, no, accept (a function), decline (optional), seconds
    property bool ready: true // false while something else must not be interrupted
    readonly property var entry: ready && queue.length ? queue[0] : null
    property Item before: null
    property bool settled: false // a button being pressed for something else must not answer
    property int remaining: 0
    signal shown
    visible: !!entry
    z: 50

    function ask(e) { queue = queue.concat([e]) }
    function drop(kind) { queue = queue.filter(e => e.kind !== kind) }
    function answer(yes) {
        const e = entry
        if (!e) return
        queue = queue.slice(1)
        if (yes) e.accept()
        else if (e.decline) e.decline()
    }
    onEntryChanged: {
        if (entry) {
            if (!activeFocus) before = Window.activeFocusItem
            settled = false; settle.restart(); remaining = entry.seconds; yes.forceActiveFocus(); shown()
        } else if (before) { before.forceActiveFocus(); before = null }
    }
    Timer { id: settle; interval: 700; onTriggered: prompt.settled = true }
    Timer { interval: 1000; repeat: true; running: prompt.visible; onTriggered: if (--prompt.remaining <= 0) prompt.answer(false) }
    Keys.onPressed: e => {
        e.accepted = true
        if (e.isAutoRepeat || !settled) return
        if (e.key === Qt.Key_Left) yes.forceActiveFocus()
        else if (e.key === Qt.Key_Right && no.visible) no.forceActiveFocus()
        else if (Theme.isBack(e)) answer(false)
    }

    Rectangle {
        anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 32 }
        width: 620; height: words.height + 122; radius: 32; color: "#fa1d2024"
        border { width: 1; color: Theme.outlineVariant }
        MouseArea { anchors.fill: parent; enabled: desktop.active }
        Column {
            id: words
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 24 }
            spacing: 4
            Label { width: parent.width; text: prompt.entry?.title ?? ""; color: Theme.primary; font { pixelSize: 18; weight: Font.Medium } }
            Label { width: parent.width; wrapMode: Text.WordWrap; maximumLineCount: 3; text: prompt.entry?.text ?? ""; font { pixelSize: 25; weight: Font.Medium } }
            Label { width: parent.width; visible: text; text: prompt.entry?.more ?? ""; color: Theme.dim; font.pixelSize: 17 }
        }
        Row {
            anchors { left: parent.left; bottom: parent.bottom; margins: 20 }
            spacing: 12
            // Swallows the press while the prompt has only just appeared.
            PushButton { id: yes; focus: true; width: 284; height: 54; text: prompt.entry?.yes ?? ""; onClicked: if (prompt.settled) prompt.answer(true) }
            PushButton { id: no; visible: text; width: 284; height: 54; text: prompt.entry?.no ?? ""; onClicked: if (prompt.settled) prompt.answer(false) }
        }
    }
}
