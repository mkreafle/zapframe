import QtQuick
import Zapframe

FocusScope {
    id: login
    property Item keyboard
    signal cancelled

    property bool list // asking for an M3U playlist rather than a server login

    function load(forList) {
        list = forList ?? false
        const a = backend.account, p = backend.playlist
        server.text = list ? p.url : a.server; epg.text = list ? p.epgUrl : a.epgUrl
        user.text = a.user; password.text = a.password
        server.forceActiveFocus()
    }
    function submit() {
        if (backend.busy) return
        if (list) backend.openPlaylist(server.text, epg.text)
        else backend.login(server.text, user.text, password.text, epg.text)
    }
    function edit(field) { keyboard.open(field.label, field.text, field.secret, null, (ok, text) => { if (ok) field.text = text; field.forceActiveFocus() }) }

    Column {
        anchors { left: parent.left; leftMargin: 48; verticalCenter: parent.verticalCenter }
        width: 420; spacing: 16
        Label { text: "Zapframe"; color: Theme.primary; font { pixelSize: 60; weight: Font.Medium } }
        Label {
            width: parent.width; wrapMode: Text.WordWrap
            text: login.list ? "Enter the address of an M3U playlist. In Desktop Mode you can paste it with Ctrl+V."
                             : "Sign in with the Xtream Codes details from your TV provider or your own server."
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
            const order = [server, user, password, epg, connectButton, listButton, tunerButton].filter(i => i.visible)
            const at = order.findIndex(i => i.activeFocus)
            if (e.key === Qt.Key_Down && at < order.length - 1) { order[at + 1].forceActiveFocus(); e.accepted = true }
            else if (e.key === Qt.Key_Up && at > 0) { order[at - 1].forceActiveFocus(); e.accepted = true }
            else if (e.key === Qt.Key_Menu) { login.submit(); e.accepted = true }
            else if (e.key === Qt.Key_Escape && backend.hasSource) { login.cancelled(); e.accepted = true }
        }
        Field { id: server; focus: true; label: login.list ? "Playlist address" : "Server address"; placeholder: login.list ? "https://example.com/list.m3u" : "https://example.com"
            onKeyboardRequested: login.edit(server); onSubmitted: (login.list ? epg : user).forceActiveFocus() }
        Field { id: user; visible: !login.list; label: "Username"
            onKeyboardRequested: login.edit(user); onSubmitted: password.forceActiveFocus() }
        Field { id: password; visible: !login.list; label: "Password"; secret: true
            onKeyboardRequested: login.edit(password); onSubmitted: login.submit() }
        Field { id: epg; label: "Guide address (optional)"; placeholder: login.list ? "Uses the one the playlist names" : "Uses the server's own guide"
            onKeyboardRequested: login.edit(epg); onSubmitted: login.submit() }
        PushButton { id: connectButton; text: backend.busy ? "Connecting…" : "Connect"; onClicked: login.submit() }
        Row {
            spacing: 12
            Keys.onPressed: e => {
                if (e.key === Qt.Key_Right && listButton.activeFocus) tunerButton.forceActiveFocus()
                else if (e.key === Qt.Key_Left && tunerButton.activeFocus) listButton.forceActiveFocus()
                else return
                e.accepted = true
            }
            PushButton { id: listButton; width: 274; text: login.list ? "Server Login" : "M3U Playlist"; onClicked: login.load(!login.list) }
            PushButton { id: tunerButton; width: 274; text: "HDHomeRun"
                onClicked: {
                    if (!backend.hasTuner) login.keyboard.open("HDHomeRun address", "", false, null, (ok, text) => { if (ok) backend.addTuner(text); tunerButton.forceActiveFocus() })
                    else if (backend.source === "hdhr") { backend.reload(); login.cancelled() }
                    else backend.source = "hdhr"
                } }
        }
    }
}
