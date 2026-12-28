pragma Singleton
import QtQuick
import Zapframe

QtObject {
    // Material 3 dark, the same tones as Azahar VR's menu
    readonly property color surface: "#111418"
    readonly property color low: "#191c20"
    readonly property color container: "#1d2024"
    readonly property color high: "#272a2f"
    readonly property color highest: "#32353a"
    readonly property color text: "#e1e2e8"
    readonly property color dim: "#c3c7cf"
    readonly property color outline: "#8d9199"
    readonly property color outlineVariant: "#42474e"
    readonly property color primary: "#a0cafd"
    readonly property color primaryInk: "#003258"
    readonly property color secondary: "#3b4858"
    readonly property color secondaryInk: "#d6e3f7"
    readonly property color recording: "#ff5449"
    readonly property color error: "#ffb4ab"
    readonly property color errorContainer: "#93000a"
    readonly property color errorInk: "#ffdad6"

    function clock(secs) { return Qt.formatTime(new Date(secs * 1000), Qt.locale().timeFormat(Locale.ShortFormat)) }
    function span(p) { return p ? clock(p.start) + " – " + clock(p.stop) : "" }
    // "Now", "8:00 PM", "Tomorrow 8:00 PM" or "Tue 8:00 PM"
    function when(p) {
        const now = Date.now() / 1000
        if (p.start <= now) return "On now, until " + clock(p.stop)
        const day = new Date(p.start * 1000), today = new Date()
        const days = Math.round((new Date(day.getFullYear(), day.getMonth(), day.getDate()) - new Date(today.getFullYear(), today.getMonth(), today.getDate())) / 86400000)
        return (days === 0 ? "" : days === 1 ? "Tomorrow " : Qt.formatDate(day, days < 7 ? "ddd " : "ddd d MMM ")) + clock(p.start)
    }
    function day(secs) { return Qt.formatDate(new Date(secs * 1000), "ddd d MMM") }
    function progress(start, stop) {
        return stop > start ? Math.max(0, Math.min(1, (Date.now() / 1000 - start) / (stop - start))) : 0
    }
    // A on a controller, Enter on a keyboard
    function isOk(e) { return e.key === Qt.Key_Select || e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Space }
    function isBack(e) { return e.key === Qt.Key_Escape || e.key === Qt.Key_Back || e.key === Qt.Key_Backspace }
}
