import QtQuick
import Zapper
import QtQuick.Window

Window {
    id: root
    width: 1280; height: 800
    minimumWidth: 640; minimumHeight: 400
    visible: !desktop.active
    visibility: desktop.active ? Window.Hidden : startWindowed ? Window.Windowed : Window.FullScreen
    title: "Zapper"
    color: "black"

    property string page
    property int currentId: 0
    property int tick: 0
    property bool started: false
    readonly property var current: { tick; backend.guideRevision; return backend.channel(currentId) }

    readonly property bool isFull: visibility === Window.FullScreen
    function setFull(full) {
        if (!desktop.active) visibility = full ? Window.FullScreen : Window.Windowed
        else if (full) desktop.fullScreen(root, backend.monitor)
        else desktop.windowed(root, backend.windowSize)
    }
    function toggleFull() { const full = !isFull; backend.fullScreen = full; setFull(full) }
    // The window's size is kept for next time, once it has stopped changing.
    onWidthChanged: sizeTimer.restart()
    onHeightChanged: sizeTimer.restart()
    Timer { id: sizeTimer; interval: 500; onTriggered: if (desktop.active && root.visibility === Window.Windowed) backend.windowSize = Qt.size(root.width, root.height) }
    function louder(by) { if (by > 0 || !backend.muted) backend.volume += by; volumeNote.show() }

    // Shows the new channel at once but only opens the stream after a pause, so holding a
    // direction to surf does not hammer the server.
    function tune(id, delay) {
        wantedId = 0
        if (!id) return
        slept = false
        currentId = id
        watch.steering = false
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

    Component.onCompleted: {
        if (desktop.active) setFull(backend.fullScreen && !startWindowed)
        show(backend.hasSource ? "browse" : "login")
    }
    onClosing: player.stop()
    // Ctrl+Q quits from anywhere; F11 toggles full screen
    Shortcut { sequences: ["Ctrl+Q"]; onActivated: Qt.quit() }
    Shortcut { sequences: ["F11"]; onActivated: root.toggleFull() }
    component VolumeKey: Shortcut { enabled: desktop.active && !root.typing }
    readonly property bool typing: page === "login" || keyboard.visible || (page === "settings" && settings.sharing)
    VolumeKey { sequences: ["+", "="]; onActivated: root.louder(5) }
    VolumeKey { sequences: ["-"]; onActivated: root.louder(-5) }
    VolumeKey { sequences: ["M"]; autoRepeat: false; onActivated: { backend.muted = !backend.muted; volumeNote.show() } }

    Timer { id: zapTimer; onTriggered: { player.play(backend.streamUrl(root.currentId, false), backend.streamUrl(root.currentId, true), backend.userAgent(root.currentId), backend.referrer(root.currentId)); backend.markWatched(root.currentId) } }
    // Burn-in protection. Without a moving picture the screen saver takes over; with one, a menu that
    // was left open gives way to it.
    readonly property bool moving: player.state === Player.Playing && !player.paused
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

    // Sleep timer: off, a number of minutes, or the end of the programme (-1).
    readonly property var sleepChoices: [0, 15, 30, 45, 60, 90, 120].concat(current.now ? [-1] : [])
    property int sleepChoice: 0
    property double sleepAt: 0
    property bool slept: false
    readonly property string sleepText: { tick; return !sleepAt ? "Off" : sleepChoice < 0 ? "End of programme, " + Theme.clock(sleepAt) : sleepChoice + " min, at " + Theme.clock(sleepAt) }
    function setSleep(minutes) {
        sleepChoice = minutes
        sleepAt = !minutes ? 0 : minutes < 0 ? current.now.stop : Math.floor(Date.now() / 1000) + minutes * 60
        prompt.drop("sleep")
    }
    function stepSleep(by) {
        const at = Math.max(0, sleepChoices.indexOf(sleepChoice)), n = sleepChoices.length
        setSleep(sleepChoices[(at + by + n) % n])
    }
    Timer {
        interval: 1000; repeat: true; running: root.sleepAt > 0
        property double warned: 0
        onTriggered: {
            const left = root.sleepAt - Date.now() / 1000
            if (left <= 0) {
                root.setSleep(0)
                if (!player.wanted) return
                zapTimer.stop(); player.stop(); root.slept = true; root.show("watch")
            } else if (left <= 60 && warned !== root.sleepAt && player.wanted) {
                warned = root.sleepAt
                prompt.ask({ kind: "sleep", title: "Sleep timer", text: "TV stops in a minute", yes: "Keep Watching", no: "OK", seconds: Math.ceil(left), accept: () => root.setSleep(0) })
            }
        }
    }

    // Reminders. One for another source switches to it and waits for its channels.
    property int wantedId: 0
    function follow(r) {
        if (r.source === backend.source) return watchChannel(r.id)
        wantedId = r.id
        backend.source = r.source
    }
    // Discord gets names, times and the guide's description. Addresses, logos included, can give the server away.
    property double watchingSince: 0
    readonly property bool watching: player.wanted && headset.worn
    onWatchingChanged: watchingSince = watching ? Math.floor(Date.now() / 1000) : 0
    readonly property var shared: {
        if (!watching || !backend.discord) return {}
        if (backend.discord === 1 || !current.name) return { start: watchingSince }
        const p = current.now
        return p ? { title: p.title, episode: p.subtitle, channel: current.name, synopsis: p.desc, start: p.start, stop: p.stop } : { title: current.name, start: watchingSince }
    }
    Binding { target: discord; property: "activity"; value: root.shared }
    Binding { target: discord; property: "enabled"; value: backend.discord > 0 }
    Binding { target: keepAwake; property: "active"; value: backend.keepAwake && player.wanted && headset.worn && !pausedLong.done }
    Timer { id: pausedLong; property bool done: false; interval: 3600000; running: player.paused; onRunningChanged: done = false; onTriggered: done = true }

    Connections {
        target: backend
        function onPreferencesChanged() { player.placeTape() }
        function onReminderDue(r) {
            if (r.source === backend.source && r.id === root.currentId && player.wanted) return // already there
            prompt.ask({ kind: "reminder", title: (r.start > Date.now() / 1000 ? "Starting now" : "Started at " + Theme.clock(r.start)) + " on " + r.num + "  " + r.name,
                text: r.title, more: r.subtitle, yes: "Watch", no: "Dismiss", seconds: 60, accept: () => root.follow(r) })
        }
        function onReady() {
            browse.setCategory(browse.category)
            if (root.page === "browse") browse.focusContent()
            if (!root.started && backend.resumeLast && backend.channels.rowOf(backend.lastChannel()) >= 0 && root.page === "browse")
                root.watchChannel(backend.lastChannel())
            if (root.wantedId) { const id = root.wantedId; root.wantedId = 0; if (backend.channel(id).id) root.watchChannel(id) }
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
        function placeTape() {
            const place = backend.rewindPlace, s = backend.share("rewind")
            setTapePlace(place === 1 ? backend.rewindFolder : place === 2 ? s.address : "", s.user, s.password, backend.rewindSize * 1e9)
        }
        Component.onCompleted: placeTape()
        volume: !desktop.active ? 100 : backend.muted ? 0 : backend.volume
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
            info: root.current; tick: root.tick; fullScreen: root.isFull
            onToggleFullScreen: root.toggleFull()
            onLouder: by => root.louder(by)
            sleepText: root.sleepText; slept: root.slept
            onSleepChanged: by => root.stepSleep(by)
            onAgain: root.tune(root.currentId, 0)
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
            MouseArea { anchors.fill: parent; acceptedButtons: Qt.LeftButton | Qt.BackButton; onClicked: if (root.currentId) root.show("watch") }

            Rectangle {
                id: shell
                anchors { fill: parent; margins: 20 }
                radius: 40; color: Theme.container
                MouseArea { // clicks and scrolling stop here
                    anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: e => e.accepted = true
                    onClicked: e => { if (e.button === Qt.BackButton && root.currentId && root.page !== "login") root.show("watch") }
                }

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
                            currentId: root.currentId; streamInfo: player.streamInfo; tapeStored: player.stored; watching: player.rewindable; fullScreen: root.isFull
                            onToggleFullScreen: root.toggleFull()
                            onMonitorChosen: if (root.isFull) root.setFull(true)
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
                        readonly property var tv: root.currentId ? [["B", "Esc", "Back to TV", [Qt.Key_Escape]]] : []
                        entries: rail.atQuit ? [["A", "Enter", "Quit", [Qt.Key_Return]]].concat(tv)
                               : root.page === "browse" && browse.finding ? (browse.hit ? [["A", "Enter", !browse.hitLater ? "Watch" : browse.hitReminded ? "Remove reminder" : "Remind me", [Qt.Key_Return]]] : []).concat([[gamepad.oneHanded ? "R1" : "L1 R1", "[ ]", "Group", [Qt.Key_BracketLeft, Qt.Key_BracketRight]], ["☰", "S", "Settings", [Qt.Key_S]]]).concat(tv)
                               : root.page === "browse" ? [["A", "Enter", "Watch", [Qt.Key_Return]], ["X", "F", "Favourite", [Qt.Key_F]], ["Y", "G", "Guide", [Qt.Key_G]], [gamepad.oneHanded ? "R1" : "L1 R1", "[ ]", "Group", [Qt.Key_BracketLeft, Qt.Key_BracketRight]], ["☰", "S", "Settings", [Qt.Key_S]]].concat(tv)
                               : root.page === "guide" ? [["A", "Enter", !guide.later ? "Watch channel" : guide.reminded ? "Remove reminder" : "Remind me", [Qt.Key_Return]], [gamepad.oneHanded ? "R1" : "L1 R1", "[ ]", "2 hours", [Qt.Key_BracketLeft, Qt.Key_BracketRight]], [gamepad.oneHanded ? "R2" : "L2", "Home", "Now", [Qt.Key_Home]], ["X", "F", "Favourite", [Qt.Key_F]]].concat(tv)
                               : root.page === "settings" && settings.sharing ? [["A", "Enter", gamepad.inUse ? "Type or save" : "Next", [Qt.Key_Return]], ["B", "Esc", "Cancel", [Qt.Key_Escape]]]
                               : root.page === "settings" && settings.hiding ? [["A", "Enter", "Hide or show", [Qt.Key_Return]], ["X", "F", "Show all", [Qt.Key_F]], ["B", "Esc", "Done", [Qt.Key_Escape]]]
                               : root.page === "settings" ? [["A", "Enter", "Change", [Qt.Key_Return]]].concat(tv)
                               : [["A", "Enter", gamepad.inUse ? "Edit" : "Next", [gamepad.inUse ? Qt.Key_Select : Qt.Key_Return]], ["☰", "Menu", "Connect", [Qt.Key_Menu]]].concat(backend.hasSource ? [["B", "Esc", "Cancel", [Qt.Key_Escape]]] : [])
                    }
                    IconButton {
                        visible: desktop.active
                        anchors { right: clock.left; rightMargin: 12; verticalCenter: clock.verticalCenter }
                        icon: root.isFull ? "fullscreen_exit" : "fullscreen"; onClicked: root.toggleFull()
                    }
                    Label {
                        id: clock
                        anchors { right: parent.right; rightMargin: 28; bottom: parent.bottom; bottomMargin: 18 }
                        text: { root.tick; return Theme.clock(Date.now() / 1000) }
                        font { pixelSize: 19; weight: Font.Medium }
                    }
                }
            }
            Keyboard { id: keyboard }
        }
        Rectangle { // shown briefly when the volume changes
            id: volumeNote
            function show() { visible = true; volumeTimer.restart() }
            visible: false
            anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 32 }
            width: 170; height: 56; radius: 28; color: "#f21d2024"
            Row {
                anchors.centerIn: parent; spacing: 12
                Icon { name: backend.muted || !backend.volume ? "volume_off" : "volume_up"; size: 28 }
                Label { anchors.verticalCenter: parent.verticalCenter; text: backend.muted ? "Muted" : backend.volume + "%"; font { pixelSize: 21; weight: Font.Medium } }
            }
            Timer { id: volumeTimer; interval: 1500; onTriggered: volumeNote.visible = false }
        }
        Prompt {
            id: prompt
            anchors.fill: parent
            ready: !root.typing
            onShown: { root.resting = false; if (idle.running) idle.restart() }
        }
        Saver {
            anchors.fill: parent
            active: root.resting; tick: root.tick
            message: player.state === Player.Failed ? "Channel " + (root.current?.num ?? "") + " isn't responding" : ""
        }
    }
}
