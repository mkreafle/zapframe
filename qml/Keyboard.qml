import QtQuick
import Zapframe

// On-screen keyboard for controllers. Also accepts a physical keyboard while open.
FocusScope {
    id: kb
    property string title
    property string text
    property bool secret
    property bool shift
    property int row: 1
    property int col: 0
    property var edited: null // called on every change
    property var done: null   // called with (accepted, text)
    visible: false
    anchors.fill: parent

    readonly property var rows: [
        ["1","2","3","4","5","6","7","8","9","0"],
        ["q","w","e","r","t","y","u","i","o","p"],
        ["a","s","d","f","g","h","j","k","l","-"],
        ["z","x","c","v","b","n","m",".","_","/"],
        ["@",":","?","&","=","%","+","#","!","$"],
        ["Shift","Space","Delete","https://",".com","Done"]]

    function open(title, text, secret, edited, done) {
        kb.edited = null
        kb.title = title; kb.text = text; kb.secret = secret
        kb.edited = edited; kb.done = done
        shift = false; row = 1; col = 0
        visible = true
        forceActiveFocus()
    }
    function close(accepted) {
        visible = false
        edited = null
        done(accepted, text)
    }
    onTextChanged: if (edited) edited(text)
    function press(key) {
        if (key === "Shift") shift = !shift
        else if (key === "Space") text += " "
        else if (key === "Delete") text = text.slice(0, -1)
        else if (key === "Done") close(true)
        else { text += shift && key.length === 1 ? key.toUpperCase() : key; shift = false }
    }
    function move(dr, dc) {
        if (dr) {
            const from = rows[row].length
            row = (row + dr + rows.length) % rows.length
            col = Math.min(rows[row].length - 1, Math.floor((col + 0.5) * rows[row].length / from))
        }
        if (dc) col = (col + dc + rows[row].length) % rows[row].length
    }

    Keys.onPressed: e => {
        e.accepted = true
        switch (e.key) {
        case Qt.Key_Up: return move(-1, 0)
        case Qt.Key_Down: return move(1, 0)
        case Qt.Key_Left: return move(0, -1)
        case Qt.Key_Right: return move(0, 1)
        case Qt.Key_Select: if (!e.isAutoRepeat) press(rows[row][col]); return
        case Qt.Key_Escape: return close(false)
        case Qt.Key_Return: case Qt.Key_Enter: case Qt.Key_Menu: return close(true)
        case Qt.Key_Backspace: return press("Delete")
        }
        // Controller buttons arrive as keys without text.
        if (!e.text) {
            if (e.key === Qt.Key_F) press("Delete")
            else if (e.key === Qt.Key_G) press("Space")
            else if (e.key === Qt.Key_BracketLeft || e.key === Qt.Key_BracketRight) shift = !shift
        } else if (e.text >= " ") {
            text += e.text
        }
    }

    Rectangle { anchors.fill: parent; color: "#b0000000"; MouseArea { anchors.fill: parent; onClicked: kb.close(false) } }
    Rectangle {
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 500; topLeftRadius: 40; topRightRadius: 40; color: Theme.container
        MouseArea { anchors.fill: parent }
        Column {
            anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 18 }
            width: 1000; spacing: 8
            Label { text: kb.title; color: Theme.dim; font.pixelSize: 16 }
            Rectangle {
                width: parent.width; height: 50; radius: 25; color: Theme.surface
                Label {
                    anchors { fill: parent; leftMargin: 22; rightMargin: 22 }
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideLeft
                    text: (kb.secret ? "•".repeat(Math.max(0, kb.text.length - 1)) + kb.text.slice(-1) : kb.text) + "▏"
                    color: Theme.text; font.pixelSize: 22
                }
            }
            Repeater {
                model: kb.rows
                Row {
                    id: keyRow
                    required property var modelData
                    required property int index
                    spacing: 8
                    Repeater {
                        model: keyRow.modelData
                        Rectangle {
                            required property string modelData
                            required property int index
                            readonly property bool current: kb.row === keyRow.index && kb.col === index
                            width: (1000 - 8 * (keyRow.modelData.length - 1)) / keyRow.modelData.length
                            height: 50; radius: 16
                            color: current ? Theme.primary : modelData === "Shift" && kb.shift ? Theme.outline : modelData.length > 1 ? Theme.secondary : Theme.high
                            Label {
                                anchors.centerIn: parent
                                text: kb.shift && modelData.length === 1 ? modelData.toUpperCase() : modelData
                                color: current ? Theme.primaryInk : Theme.text
                                font.pixelSize: 20
                            }
                            Hover { }
                            TapHandler { onTapped: { kb.row = keyRow.index; kb.col = index; kb.press(modelData) } }
                        }
                    }
                }
            }
            Hints { entries: [["A", "Enter", gamepad.inUse ? "Type" : "Done", [Qt.Key_Return]], ["X", "Backspace", "Delete", [Qt.Key_Backspace]], ["☰", "Enter", "Done", [Qt.Key_Return]], ["B", "Esc", "Cancel", [Qt.Key_Escape]]] }
        }
    }
}
