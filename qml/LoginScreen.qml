import QtQuick
import Zapper

FocusScope {
    id: login
    property Item keyboard
    signal cancelled

    function load() {
        const a = backend.account
        server.text = a.server; user.text = a.user; password.text = a.password; epg.text = a.epgUrl
        server.forceActiveFocus()
    }
    function submit() { if (!backend.busy) backend.login(server.text, user.text, password.text, epg.text) }
    function edit(field) { keyboard.open(field.label, field.text, field.secret, null, (ok, text) => { if (ok) field.text = text; field.forceActiveFocus() }) }

    Column {
        anchors { left: parent.left; leftMargin: 48; verticalCenter: parent.verticalCenter }
        width: 420; spacing: 16
        Label { text: "Zapper"; color: Theme.primary; font { pixelSize: 60; weight: Font.Medium } }
        Label {
            width: parent.width; wrapMode: Text.WordWrap
            text: "Sign in with the Xtream Codes details from your TV provider or your own server."
            color: Theme.text; font.pixelSize: 21; lineHeight: 1.25
        }
        Label {
            width: parent.width; wrapMode: Text.WordWrap
            visible: text; text: backend.error
            color: Theme.error; font.pixelSize: 19
        }
    }
    Column {
        id: form
        anchors { right: parent.right; rightMargin: 48; verticalCenter: parent.verticalCenter }
        spacing: 12
        Keys.onPressed: e => {
            const order = [server, user, password, epg, connectButton, tunerButton]
            const at = order.findIndex(i => i.activeFocus)
            if (e.key === Qt.Key_Down && at < order.length - 1) { order[at + 1].forceActiveFocus(); e.accepted = true }
            else if (e.key === Qt.Key_Up && at > 0) { order[at - 1].forceActiveFocus(); e.accepted = true }
            else if (e.key === Qt.Key_Menu) { login.submit(); e.accepted = true }
            else if (e.key === Qt.Key_Escape && backend.hasSource) { login.cancelled(); e.accepted = true }
        }
        Field { id: server; focus: true; label: "Server address"; placeholder: "https://example.com"
            onKeyboardRequested: login.edit(server); onSubmitted: user.forceActiveFocus() }
        Field { id: user; label: "Username"
            onKeyboardRequested: login.edit(user); onSubmitted: password.forceActiveFocus() }
        Field { id: password; label: "Password"; secret: true
            onKeyboardRequested: login.edit(password); onSubmitted: login.submit() }
        Field { id: epg; label: "Guide address (optional)"; placeholder: "Uses the server's own guide"
            onKeyboardRequested: login.edit(epg); onSubmitted: login.submit() }
        PushButton { id: connectButton; text: backend.busy ? "Connecting…" : "Connect"; onClicked: login.submit() }
        PushButton { id: tunerButton; text: backend.hasTuner ? "Watch HDHomeRun Instead" : "Use an HDHomeRun"
            onClicked: {
                if (!backend.hasTuner) login.keyboard.open("HDHomeRun address", "", false, null, (ok, text) => { if (ok) backend.addTuner(text); tunerButton.forceActiveFocus() })
                else if (backend.source === "hdhr") { backend.reload(); login.cancelled() }
                else backend.source = "hdhr"
            } }
    }
}
