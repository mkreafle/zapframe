import QtQuick
import Zapper
import QtQuick.Window

Window {
    id: root
    width: 1280; height: 800
    minimumWidth: 640; minimumHeight: 400
    visible: true
    visibility: startWindowed ? Window.Windowed : Window.FullScreen
    title: "Zapper"
    color: "black"

    property string page
    property int currentId: 0
    property int tick: 0
    property bool started: false
    readonly property var current: { tick; backend.guideRevision; return backend.channel(currentId) }

    // Shows the new channel at once but only opens the stream after a pause, so holding a
    // direction to surf does not hammer the server.
    function tune(id, delay) {
        if (!id) return
        currentId = id
        watch.flash()
        backend.clearProblem()
        zapTimer.interval = delay
        zapTimer.restart()
    }
    function zap(by) {
        const n = backend.channels.count
        if (!n) return
        const row = backend.channels.rowOf(currentId)
        tune(backend.channels.idAt(row < 0 ? 0 : (row + by + n) % n), 400)
    }
    function show(name) {
        page = name
        if (name === "watch") { watch.forceActiveFocus(); watch.flash() }
        else if (name === "login") login.load()
        else { pages[name].open(); pages[name].focusContent() }
    }
    readonly property var pages: ({ browse: browse, guide: guide, settings: settings })
    function watchChannel(id) {
        if (id !== currentId || !player.wanted) tune(id, 0)
        show("watch")
    }

    Component.onCompleted: show(backend.hasSource ? "browse" : "login")
    onClosing: player.stop()
    // Ctrl+Q quits from anywhere; F11 toggles full screen
    Shortcut { sequences: ["Ctrl+Q"]; onActivated: Qt.quit() }
    Shortcut { sequences: ["F11"]; onActivated: root.visibility = root.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen }

    Timer { id: zapTimer; onTriggered: { player.play(backend.streamUrl(root.currentId, false), backend.streamUrl(root.currentId, true), backend.userAgent(root.currentId), backend.referrer(root.currentId)); backend.markWatched(root.currentId) } }
    // Burn-in protection. Without a moving picture the screen saver takes over; with one, a menu that
    // was left open gives way to it.
    readonly property bool moving: player.state === Player.Playing
    readonly property bool overlaid: page !== "watch" || watch.options
    property bool resting: false
    onMovingChanged: if (moving) resting = false
    Timer {
        id: idle
        interval: root.moving ? 300000 : root.page === "watch" ? 60000 : 180000
        running: !root.resting && (!root.moving || (root.overlaid && root.page !== "login"))
        onTriggered: {
            if (!root.moving) root.resting = true
            else if (root.page === "watch") watch.options = false
            else root.show("watch")
        }
    }
    Binding { target: gamepad; property: "swallow"; value: root.resting }
    Connections {
        target: gamepad
        function onActivity() { root.resting = false; if (idle.running) idle.restart() }
    }

    Timer { interval: 15000; running: true; repeat: true; onTriggered: root.tick++ }
    Binding { target: keepAwake; property: "active"; value: backend.keepAwake && player.wanted && headset.worn }

    Connections {
        target: backend
        function onReady() {
            browse.setCategory(browse.category)
            if (root.page === "browse") browse.focusContent()
            if (!root.started && backend.resumeLast && backend.channels.rowOf(backend.lastChannel()) >= 0 && root.page === "browse")
                root.watchChannel(backend.lastChannel())
            root.started = true
        }
        function onSourceChanged() {
            zapTimer.stop(); player.stop(); root.currentId = 0
            browse.search = ""; browse.setCategory("")
            if (root.page !== "settings") root.show("browse")
        }
        function onAccountChanged() {
            if (!backend.hasSource && root.page !== "login") { player.stop(); root.currentId = 0; root.show("login") }
        }
    }

    Player {
        id: player
        anchors.fill: parent
        hardwareDecoding: backend.hardwareDecoding
        away: !headset.worn
        onStateChanged: if (state === Player.Failed || (state === Player.Reconnecting && attempt > 1)) backend.explainFailure(root.currentId)
    }

    Item { // laid out for the Deck's 1280x800 and scaled to whatever the screen is
        id: ui
        readonly property real factor: Math.min(root.width / 1280, root.height / 720)
        width: root.width / factor; height: root.height / factor
        scale: factor; transformOrigin: Item.TopLeft

        WatchScreen {
            id: watch
            anchors.fill: parent
            visible: root.page === "watch"
            player: player
            info: root.current; tick: root.tick
            onZap: by => root.zap(by)
            onLastChannel: root.tune(backend.previousChannel(), 0)
            onOpenBrowse: root.show("browse")
            onOpenGuide: root.show("guide")
            onToggleFavourite: { backend.toggleFavourite(root.currentId); root.tick++ }
        }

        Item { // the menu floats over the picture
            id: menu
            anchors.fill: parent
            visible: root.page !== "watch"
            Rectangle { anchors.fill: parent; color: "#80000000" }
            TapHandler { onTapped: if (root.currentId) root.show("watch") }

            Rectangle {
                id: shell
                anchors { fill: parent; margins: 20 }
                radius: 40; color: Theme.container
                TapHandler { }

                Keys.onPressed: e => {
                    if (root.page === "login") return
                    e.accepted = true
                    if (e.key === Qt.Key_Escape || e.key === Qt.Key_Backspace) { if (root.currentId) root.show("watch"); else rail.forceActiveFocus() }
                    else if (e.key === Qt.Key_G) root.show(root.page === "guide" ? "browse" : "guide")
                    else if (e.key === Qt.Key_Menu || e.key === Qt.Key_S) root.show(root.page === "settings" ? "browse" : "settings")
                    else e.accepted = false
                }

                Rail {
                    id: rail
                    height: parent.height
                    visible: root.page !== "login"
                    page: root.page; canWatch: root.currentId > 0
                    onChosen: name => {
                        if (name === "watch") return root.show("watch")
                        root.page = name
                        root.pages[name].open()
                        rail.forceActiveFocus()
                    }
                    onEntered: root.pages[root.page].focusContent()
                }
                Rectangle {
                    id: panel
                    anchors { fill: parent; margins: 14; leftMargin: rail.visible ? rail.width : 14 }
                    radius: 30; color: Theme.surface

                    Item {
                        id: content
                        anchors { fill: parent; margins: 24; bottomMargin: 60 }
                        BrowseScreen {
                            id: browse
                            anchors.fill: parent
                            visible: root.page === "browse"
                            currentId: root.currentId; tick: root.tick; keyboard: keyboard
                            onPicked: id => root.watchChannel(id)
                            onLeaveLeft: rail.forceActiveFocus()
                        }
                        GuideScreen {
                            id: guide
                            anchors.fill: parent
                            visible: root.page === "guide"
                            currentId: root.currentId; tick: root.tick
                            onPicked: id => root.watchChannel(id)
                            onLeaveLeft: rail.forceActiveFocus()
                        }
                        SettingsScreen {
                            id: settings
                            anchors.fill: parent
                            visible: root.page === "settings"
                            streamInfo: player.streamInfo
                            onLeaveLeft: rail.forceActiveFocus()
                            onEditAccount: root.show("login")
                            onEditPlaylist: { root.show("login"); login.load(true) }
                            keyboard: keyboard
                        }
                        LoginScreen {
                            id: login
                            anchors.fill: parent
                            visible: root.page === "login"
                            keyboard: keyboard
                            onCancelled: root.show("settings")
                        }
                    }
                    Hints {
                        anchors { left: parent.left; leftMargin: 26; bottom: parent.bottom; bottomMargin: 18 }
                        readonly property var tv: root.currentId ? [["B", "Esc", "Back to TV"]] : []
                        entries: rail.atQuit ? [["A", "Enter", "Quit"]].concat(tv)
                               : root.page === "browse" ? [["A", "Enter", "Watch"], ["X", "F", "Favourite"], ["Y", "G", "Guide"], [gamepad.oneHanded ? "R1" : "L1 R1", "[ ]", "Group"], ["☰", "S", "Settings"]].concat(tv)
                               : root.page === "guide" ? [["A", "Enter", "Watch channel"], [gamepad.oneHanded ? "R1" : "L1 R1", "[ ]", "2 hours"], [gamepad.oneHanded ? "R2" : "L2", "Home", "Now"], ["X", "F", "Favourite"]].concat(tv)
                               : root.page === "settings" ? [["A", "Enter", "Change"]].concat(tv)
                               : [["A", "Enter", gamepad.inUse ? "Edit" : "Next"], ["☰", "Menu", "Connect"]].concat(backend.hasSource ? [["B", "Esc", "Cancel"]] : [])
                    }
                    Label {
                        anchors { right: parent.right; rightMargin: 28; bottom: parent.bottom; bottomMargin: 18 }
                        text: { root.tick; return Theme.clock(Date.now() / 1000) }
                        font { pixelSize: 19; weight: Font.Medium }
                    }
                }
            }
            Keyboard { id: keyboard }
        }
        Saver {
            anchors.fill: parent
            active: root.resting; tick: root.tick
            message: player.state === Player.Failed ? "Channel " + (root.current?.num ?? "") + " isn't responding" : ""
        }
    }
}
