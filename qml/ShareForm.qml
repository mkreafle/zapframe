import QtQuick
import Zapframe

// Asks for a network share and tries it out before it is saved.
FocusScope {
    id: form
    property Item keyboard
    property string which // what it is for: rewind or recordings
    property string purpose
    signal done(bool saved)

    function open(which, purpose) {
        form.which = which; form.purpose = purpose
        const s = backend.share(which)
        address.text = s.address; user.text = s.user; password.text = s.password
        backend.clearShareProblem()
        address.forceActiveFocus()
    }
    function submit() { if (!backend.shareBusy) backend.saveShare(which, address.text, user.text, password.text) }
    function edit(field) { keyboard.open(field.label, field.text, field.secret, null, (ok, text) => { if (ok) field.text = text; field.forceActiveFocus() }) }
    Connections {
        target: backend
        enabled: form.visible
        function onShareSaved() { form.done(true) }
    }

    Column {
        anchors { left: parent.left; leftMargin: 24; verticalCenter: parent.verticalCenter }
        width: 400; spacing: 16
        Label { text: "Network Share"; font { pixelSize: 34; weight: Font.Medium } }
        Label { width: parent.width; wrapMode: Text.WordWrap; text: form.purpose + "\n\nZapframe makes its own files there and leaves everything else alone."; color: Theme.text; font.pixelSize: 19; lineHeight: 1.25 }
        Label { width: parent.width; wrapMode: Text.WordWrap; visible: text; text: backend.shareProblem; color: Theme.error; font.pixelSize: 19 }
    }
    Column {
        anchors { right: parent.right; rightMargin: 24; verticalCenter: parent.verticalCenter }
        spacing: 12
        Keys.onPressed: e => {
            const order = [address, user, password, save]
            const at = order.findIndex(i => i.activeFocus)
            if (e.key === Qt.Key_Down && at < order.length - 1) order[at + 1].forceActiveFocus()
            else if (e.key === Qt.Key_Up && at > 0) order[at - 1].forceActiveFocus()
            else if (e.key === Qt.Key_Escape || e.key === Qt.Key_Back) form.done(false)
            else return
            e.accepted = true
        }
        Field { id: address; focus: true; label: "Share and folder"; placeholder: "smb://server/share/folder"; onKeyboardRequested: form.edit(address); onSubmitted: user.forceActiveFocus() }
        Field { id: user; label: "Username"; placeholder: "Empty for a share that is open to everyone"; onKeyboardRequested: form.edit(user); onSubmitted: password.forceActiveFocus() }
        Field { id: password; label: "Password"; secret: true; onKeyboardRequested: form.edit(password); onSubmitted: form.submit() }
        PushButton { id: save; text: backend.shareBusy ? "Checking…" : "Save"; onClicked: form.submit() }
    }
}
