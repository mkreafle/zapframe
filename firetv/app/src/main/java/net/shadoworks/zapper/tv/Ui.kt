package net.shadoworks.zapper.tv

import android.content.Context
import android.graphics.Canvas
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.text.format.DateFormat
import android.text.format.DateUtils
import android.view.KeyEvent
import android.view.View
import androidx.media3.common.C
import org.json.JSONObject
import java.util.Date
import java.util.Locale
import kotlin.math.abs
import kotlin.math.floor

/** Every screen, drawn over the picture and worked with the remote. */
class Ui(context: Context, private val store: Store, private val tv: Tv, private val host: Host) : View(context) {
    interface Host { fun ask(title: String, text: String, done: (String) -> Unit); fun login(playlist: Boolean); fun quit() }
    private class Chip(val id: String, val name: String, val icon: String = "")
    private class Question(val kind: String, val title: String, val text: String, val more: String, val yes: String, val no: String, val seconds: Int, val accept: () -> Unit)
    private class Choice(val name: String, val note: String = "", val act: () -> Unit = {})
    private class Sheet(val title: String, val text: String, val items: List<Choice>)
    private class Item(val name: String, val note: String, val value: String? = null, val on: Boolean? = null, val act: (Int) -> Unit)

    private val pen = Pen()
    private val main = Handler(Looper.getMainLooper())
    private val logos = Logos(context) { invalidate() }
    private val recorder = Recorder(store)
    private var sheet: Sheet? = null; private var sheetAt = 0
    private var film: Recording? = null // the recording being watched instead of a channel
    private var steering = false // the arrows move along the tape
    private var tab = 0; private var rec = 0; private val recScroll = Glide() // of the recordings
    private val onTv get() = current != 0 || film != null
    var page = "browse"; private set
    private var zone = "list" // rail, chips or list
    private var quitting = false
    var current = 0; private set // channel playing now
    private var category = ""; private var search = ""
    private var rows = listOf<Channel>()
    private var row = 0; private var chip = 0; private var setting = 0
    private val listScroll = Glide(); private val guideScroll = Glide(); private val chipScroll = Glide(); private val setScroll = Glide()
    private var from = 0L; private var cursor = 0L
    private var banner = true; private val slide = Glide(1f)
    private var options = false; private var option = 0
    private var slow = false
    // Search results and reminders: programmes in place of channels
    private var hits = listOf<Entry>(); private var hit = 0; private val hitScroll = Glide(); private var finding = false
    private var looked: List<Any> = emptyList()
    private val listsHits get() = category == "search" || category == "reminders"
    private var hiding = false; private var hideRow = 0; private val hideScroll = Glide()
    private var started = false

    /** Moves smoothly towards its goal, one step per frame. */
    private inner class Glide(var at: Float = 0f) {
        var goal = at
        fun step(): Float { if (abs(goal - at) < 0.5f && abs(goal) + abs(at) > 1.01f || abs(goal - at) < 0.004f) at = goal else { at += (goal - at) * 0.34f; postInvalidateOnAnimation() }; return at }
        fun jump(to: Float) { goal = to; at = to }
    }

    init {
        isFocusable = true; isFocusableInTouchMode = true
        store.changed = { refilter(); invalidate() }
        store.ready = {
            val empty = rows.isEmpty()
            refilter(); if (page == "browse") { toCurrent(); if (empty && zone == "chips" && rows.isNotEmpty()) zone = "list" }
            val last = store.recent.firstOrNull()
            if (!started && store.resumeLast && page == "browse" && last != null && store.find(last) != null) watch(last)
            started = true
            if (wanted != 0) { val id = wanted; wanted = 0; if (store.find(id) != null) watch(id) }
        }
        recorder.changed = { film?.let { f -> recorder.find(f.id)?.let { film = it; tv.growing(it.state == Recording.State.RUNNING) } }; aimRec(); invalidate() }
        recorder.start(); recorder.search()
        tv.rewind = Tv.Rewind.entries[store.rewind.coerceIn(0, 2)]
        tv.ended = { endFilm() }
        store.sourceChanged = {
            main.removeCallbacks(open); if (film == null) tv.stop(); current = 0; steering = false; search = ""; category = ""; chip = 0; row = 0; hits = emptyList(); looked = emptyList(); hiding = false
            if (page == "watch" && film == null) page = "browse"; zone = if (page == "browse") "list" else zone; refilter(); invalidate()
        }
        tv.changed = {
            if (tv.state == Tv.State.PLAYING && !settled) flash()
            settled = tv.state == Tv.State.PLAYING
            main.removeCallbacks(slowly); slow = false
            if (tv.state == Tv.State.LOADING) main.postDelayed(slowly, 5000)
            invalidate()
        }
        main.post(object : Runnable { override fun run() { store.refreshOldGuide(); invalidate(); main.postDelayed(this, 15000) } })
        main.post(object : Runnable { override fun run() { everySecond(); main.postDelayed(this, 1000) } })
        touched()
    }
    private var settled = false
    private val slowly = Runnable { slow = true; invalidate() }

    // ---- moving about

    private fun now() = System.currentTimeMillis() / 1000
    private fun slot(t: Long) = Math.floorDiv(t, 1800L) * 1800
    private fun clock(t: Long): String = DateFormat.getTimeFormat(context).format(Date(t * 1000))
    private fun span(p: Programme) = clock(p.start) + " – " + clock(p.stop)
    private fun part(p: Programme) = ((now() - p.start).toFloat() / (p.stop - p.start)).coerceIn(0f, 1f)
    private fun airing(c: Channel): Programme? { val l = store.programmes(c); val i = l.indexAt(now()); return if (i < 0) null else l[i] }
    private fun coming(c: Channel, n: Int) = now().let { t -> store.programmes(c).asSequence().filter { it.start > t }.take(n).toList() }

    private fun chips(): List<Chip> {
        val s = store.sources
        return (if (s.size > 1) listOf(Chip("source", (s.firstOrNull { it.id == store.source } ?: s[0]).name, "swap")) else emptyList()) +
            Chip("", "All") + Chip("favourites", "Favourites", "star") + Chip("recent", "Recent", "history") +
            (if (store.reminders.isEmpty()) emptyList() else listOf(Chip("reminders", "Reminders", "notifications"))) +
            store.categories.map { Chip(it.id, it.name) } + Chip("search", search.ifEmpty { "Search" }, "search")
    }
    private fun refilter() {
        if (category == "reminders" && store.reminders.isEmpty()) { category = ""; if (page == "browse" && zone == "list" && store.shown.isEmpty()) zone = "chips" }
        if (category == "reminders") putHits(store.reminders) else if (category == "search") look()
        val keep = rows.getOrNull(row)?.id
        val all = store.shown
        rows = when (category) {
            "", "search", "reminders" -> all
            "favourites" -> all.filter { it.id in store.favourites }
            "recent" -> store.recent.mapNotNull { store.find(it) }.filter { it.id !in store.hidden }
            else -> all.filter { category in it.categories }
        }
        val again = rows.indexOfFirst { it.id == keep }
        if (again >= 0) row = again
        row = row.coerceIn(0, maxOf(0, rows.size - 1))
        aim()
    }
    private fun look() {
        val what = listOf(search, store.listing, store.shown)
        if (what.size == looked.size && what.indices.all { what[it] === looked[it] }) return
        looked = what; finding = true
        store.search(search) { found ->
            if (looked !== what) return@search
            finding = false
            if (category == "search") { putHits(found); if (page == "browse" && zone == "chips" && found.isNotEmpty()) zone = "list"; invalidate() }
        }
    }
    private fun putHits(list: List<Entry>) {
        val old = hits.getOrNull(hit); hits = list
        val again = if (old == null) -1 else list.indexOfFirst { it.same(old) }
        hit = (if (again >= 0) again else hit).coerceIn(0, maxOf(0, list.size - 1)); aimHits()
        if (list.isEmpty() && page == "browse" && zone == "list") zone = "chips"
    }
    private fun aimHits() { hitScroll.goal = (hit * ROW + ROW / 2 - LIST_H / 2).coerceIn(0f, maxOf(0f, hits.size * ROW - LIST_H)) }
    private fun nothing() = if (listsHits) hits.isEmpty() else rows.isEmpty()
    private fun choose(id: String) { if (id == "search" || id != category) { hits = emptyList(); hit = 0; hitScroll.jump(0f); looked = emptyList() }; category = id; refilter(); toCurrent(); zone = if (nothing()) "chips" else "list"; chip = chips().indexOfFirst { it.id == id }.coerceAtLeast(0); invalidate() }
    private fun toCurrent() { rows.indexOfFirst { it.id == current }.let { if (it >= 0) row = it }; aim(); listScroll.at = listScroll.goal; guideScroll.at = guideScroll.goal }
    private fun aim() {
        listScroll.goal = (row * ROW + ROW / 2 - LIST_H / 2).coerceIn(0f, maxOf(0f, rows.size * ROW - LIST_H))
        guideScroll.goal = (row * GROW + GROW / 2 - GUIDE_H / 2).coerceIn(0f, maxOf(0f, rows.size * GROW - GUIDE_H))
    }
    private fun step(by: Int) { row = (row + by).coerceIn(0, maxOf(0, rows.size - 1)); aim() }

    fun show(name: String, inside: Boolean = true) {
        page = name; options = false; quitting = false; hiding = false; sheet = null; steering = false; recorder.watch(name == "recordings")
        if (name == "watch") flash()
        else {
            zone = if (!inside) "rail" else if ((name == "browse" && nothing()) || (name == "recordings" && recRows() == 0)) "chips" else "list"
            when (name) { "browse" -> toCurrent(); "guide" -> { cursor = now(); from = slot(cursor); toCurrent() }; "settings" -> { setting = 0; setScroll.jump(0f); if (!recorder.active) recorder.search() }; "recordings" -> { rec = 0; recScroll.jump(0f) } }
        }
        invalidate()
    }
    private val hide: Runnable = Runnable { if (tv.paused) flash() else { banner = false; steering = false; invalidate() } }
    private fun flash() { banner = true; main.removeCallbacks(hide); main.postDelayed(hide, 5000); invalidate() }

    // Shows the new channel at once but only opens the stream after a pause, so holding a button to surf doesn't hammer the server.
    private var pending = false
    private var slept = false
    private var wanted = 0 // a channel of a source that is still loading
    private val open = Runnable {
        pending = false
        val c = store.find(current) ?: return@Runnable
        tv.tuners = store.tuners; tv.matchFilm = store.matchFilm
        tv.play(store.streamUrl(c, false), store.streamUrl(c, true), c.userAgent, c.referrer); store.watched(c.id)
    }
    private fun tune(id: Int, delay: Long) { if (store.find(id) == null) return; leaveFilm(); wanted = 0; slept = false; steering = false; current = id; pending = true; flash(); main.removeCallbacks(open); main.postDelayed(open, delay) }
    fun watch(id: Int) { if (id != current || !tv.active) tune(id, 0); show("watch") }
    fun resume() { val f = film; if (f != null) tv.playFile(recorder.video(f), recorder.token, filmAt, f.state == Recording.State.RUNNING) else if (current != 0) tune(current, 0) }
    private var filmAt = 0L
    fun away(gone: Boolean) { if (gone) { savePlace(); recorder.stop() } else recorder.start() }

    // ---- recordings

    private fun play(r: Recording, fromStart: Boolean) {
        main.removeCallbacks(open); pending = false; leaveFilm(); wanted = 0; slept = false; current = 0
        film = r; tv.matchFilm = store.matchFilm
        tv.playFile(recorder.video(r), recorder.token, if (fromStart) 0 else r.position * 1000L, r.state == Recording.State.RUNNING); show("watch")
    }
    private fun savePlace() {
        val f = film ?: return; if (!tv.recorded) return
        filmAt = tv.place
        // One that was seen to the end begins at the beginning next time.
        recorder.post("/position", JSONObject().put("id", f.id).put("seconds", if (tv.newest > 0 && filmAt > tv.newest - 60000 && !tv.stillGrowing) 0 else filmAt / 1000))
    }
    private fun leaveFilm() { if (film != null) { savePlace(); film = null } }
    private fun endFilm() { leaveFilm(); tv.stop(); show("recordings") }

    private fun ask(title: String, text: String, items: List<Choice>) { sheet = Sheet(title, text, items); sheetAt = 0; invalidate() }
    private fun notice(title: String, text: String) { if (text.isNotEmpty()) ask(title, text, listOf(Choice("OK"))) }
    private fun tell(done: String) { if (done.isNotEmpty()) notice("Recorder", done) else if (page == "watch") flash() } // the red dot is in the bar
    /** What can be done with a programme. Without one, with what is on this channel. */
    private fun offer(source: String, id: Int, p: Programme?, e: Entry? = null) {
        val here = source == store.source; val c = if (here) store.find(id) else null; val t = now(); val live = p == null || p.start <= t
        val items = ArrayList<Choice>()
        if (live && page != "watch") items += Choice("Watch") { if (here) watch(id) else { store.switchTo(source); wanted = id } }
        if (recorder.active) {
            val running = if (live) recorder.on(source, id) else null; val planned = running ?: p?.let { recorder.at(source, id, it.start) }
            val rule = p?.let { recorder.series(source, id, it.title) }
            fun stop(r: Recording) = recorder.post("/stop", JSONObject().put("id", r.id), ::tell)
            if (running != null) items += Choice("Stop Recording", "Keeps the part that is recorded.") { stop(running) }
            else if (planned != null) items += Choice("Don't Record") { stop(planned) }
            else if (c != null) items += Choice("Record", if (p == null) "There is no guide for this, so two hours or until you stop it." else Recordings.conflict(recorder.state.list, source, id, p.start, p.stop, store.tuners, recorder.state.margin)) { recorder.record(source, c, p, false, false, ::tell) }
            if (rule != null) items += Choice("Stop Recording the Series", "Keeps what was recorded.") { recorder.post("/series/remove", JSONObject().put("id", rule.id), ::tell) }
            else if (c != null && p != null) {
                items += Choice("Record Every Episode") { recorder.record(source, c, p, true, false, ::tell) }
                items += Choice("Record New Episodes", "Leaves out what the guide doesn't mark as new.") { recorder.record(source, c, p, true, true, ::tell) }
            }
        }
        if (!live) (e ?: c?.let { Entry(source, it, p!!) })?.let { r -> items += Choice(if (store.reminded(r)) "Remove Reminder" else "Remind Me") { store.toggleReminder(r) } }
        if (c != null && page != "watch") items += Choice(if (id in store.favourites) "Remove Channel from Favourites" else "Add Channel to Favourites") { store.toggleFavourite(id) }
        items += Choice("Cancel")
        val name = c?.let { "${it.number}  ${it.name}" } ?: e?.let { "${it.number}  ${it.name}" } ?: ""
        ask(p?.title ?: c?.name ?: name, (if (p == null) "" else (if (live) "On now, until ${clock(p.stop)}" else starts(p.start) + " – " + clock(p.stop)) + "  ·  ") + name, items)
    }
    private fun offerRow() { rows.getOrNull(row)?.let { offer(store.source, it.id, airing(it)) } }
    private fun offerHit(e: Entry) = offer(e.source, e.channel, if (e.start == 0L) store.find(e.channel)?.takeIf { e.source == store.source }?.let { airing(it) } else Programme(e.start, e.stop, e.title, e.subtitle, e.desc, ""), e)
    private fun recordNow() { store.find(current)?.let { offer(store.source, it.id, airing(it)) } }

    private fun done() = recorder.state.list.filter { it.state != Recording.State.PLANNED }
    private fun planned() = recorder.state.list.filter { it.state == Recording.State.PLANNED }.sortedBy { it.programme.start }
    private fun recRows() = when (tab) { 0 -> done().size; 1 -> planned().size; else -> recorder.state.series.size }
    private fun aimRec() { rec = rec.coerceIn(0, maxOf(0, recRows() - 1)); recScroll.goal = (rec * ROW + ROW / 2 - LIST_H / 2).coerceIn(0f, maxOf(0f, recRows() * ROW - LIST_H)); if (page == "recordings" && zone == "list" && recRows() == 0) zone = "chips" }
    private fun size(n: Long) = if (n >= 1000000000) "%.1f GB".format(n / 1e9) else "${n / 1000000} MB"
    private fun time(s: Long) = if (s < 3600) "%d:%02d".format(s / 60, s % 60) else "%d:%02d:%02d".format(s / 3600, s / 60 % 60, s % 60)
    private fun recOptions() {
        val gone = { id: String -> { recorder.post("/delete", JSONObject().put("id", id), ::tell) } }
        if (tab == 2) {
            val s = recorder.state.series.getOrNull(rec) ?: return
            return ask(s.title, if (s.onlyNew) "New episodes" else "Every episode", listOf(Choice("Stop Recording the Series", "Keeps what was recorded and takes back what is scheduled.") { recorder.post("/series/remove", JSONObject().put("id", s.id), ::tell) }, Choice("Cancel")))
        }
        val r = (if (tab == 0) done() else planned()).getOrNull(rec) ?: return; val p = r.programme; val items = ArrayList<Choice>()
        val stop = { recorder.post("/stop", JSONObject().put("id", r.id), ::tell) }
        if (r.state == Recording.State.PLANNED) items += Choice("Don't Record", act = stop)
        if (r.playable) {
            items += Choice(if (r.position > 30) "Continue at ${time(r.position.toLong())}" else "Play") { play(r, false) }
            if (r.position > 30) items += Choice("Play from the Beginning") { play(r, true) }
        }
        when (r.state) {
            Recording.State.RUNNING -> items += Choice("Stop Recording", "Keeps the part that is recorded.", stop)
            Recording.State.FAILED -> items += Choice("Remove from the List", act = gone(r.id))
            Recording.State.DONE, Recording.State.WAITING -> items += Choice("Delete") {
                ask("Delete this recording?", listOf(p.title, p.episodeLine).filter { it.isNotEmpty() }.joinToString("  ·  "), listOf(Choice("Keep"), Choice("Delete", "Deletes ${size(r.size)} from the recorder.") { if (film?.id == r.id) { film = null; tv.stop() }; gone(r.id)() })) }
            else -> {}
        }
        items += Choice("Cancel")
        ask(p.title, listOf(p.episodeLine, "${r.number}  ${r.name}").filter { it.isNotBlank() }.joinToString("  ·  "), items)
    }
    private fun keyRecordings(k: Int, first: Boolean): Boolean {
        val tabs = if (recorder.state.series.isEmpty()) 2 else 3
        fun turn(to: Int) { tab = to.mod(tabs); rec = 0; aimRec(); recScroll.jump(0f) }
        if (tab >= tabs) turn(0)
        when (k) {
            KeyEvent.KEYCODE_MEDIA_FAST_FORWARD, KeyEvent.KEYCODE_MEDIA_REWIND -> turn(tab + if (k == KeyEvent.KEYCODE_MEDIA_REWIND) -1 else 1)
            KeyEvent.KEYCODE_DPAD_LEFT -> if (zone == "chips" && tab > 0) turn(tab - 1) else zone = "rail"
            KeyEvent.KEYCODE_DPAD_RIGHT -> if (zone == "chips" && tab < tabs - 1) turn(tab + 1)
            KeyEvent.KEYCODE_DPAD_DOWN -> if (zone == "chips") { if (recRows() > 0) zone = "list" } else rec++
            KeyEvent.KEYCODE_DPAD_UP -> if (zone == "list") { if (rec > 0) rec-- else if (first) zone = "chips" }
            KeyEvent.KEYCODE_DPAD_CENTER -> if (!recorder.active) setUpRecorder() else if (zone == "chips") { if (recRows() > 0) zone = "list" }
                else done().getOrNull(rec).let { r -> if (tab == 0 && r != null && r.playable && r.state == Recording.State.DONE) play(r, false) else recOptions() }
            KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> recOptions()
            else -> return false
        }
        aimRec(); return true
    }

    private fun setUpRecorder() {
        if (recorder.active) {
            val others = recorder.state.devices.filter { !it.you }
            return ask("Recorder", recorder.info + if (others.isEmpty()) "" else "\nAlso paired: " + others.joinToString(", ") { it.name }, buildList {
                if (recorder.state.code.isNotEmpty() && recorder.reached) add(Choice("Add Another Device", "Shows the pairing code.") {
                    ask("Add Another Device", "On the other device, open Settings and choose Add a Recorder.\n\nAddress:  ${Recordings.host(recorder.address)}${if (recorder.state.away.let { it.isEmpty() || it == recorder.address }) "" else "\nOver Tailscale:  ${Recordings.host(recorder.state.away)}"}\nPairing code:  ${recorder.state.code}\n\nThe code works for one device, then there is a new one here.", listOf(Choice("Done"))) })
                if (others.isNotEmpty()) add(Choice("Remove a Device") { ask("Remove a Device", "It can't see or change recordings any more until it is paired again.",
                    others.take(6).map { d -> Choice(d.name) { recorder.post("/unpair", JSONObject().put("device", d.id), ::tell) } } + Choice("Cancel")) })
                add(Choice("Send It My TV Sources", "After you changed a login or added a source here.", ::sendSources))
                add(Choice("Disconnect", "It keeps its schedule and recordings.") { recorder.leave() }); add(Choice("Cancel"))
            })
        }
        host.ask("Address of the recorder", Recordings.host(recorder.found)) { address ->
            if (address.isNotBlank()) host.ask("Pairing code, from a paired device or the recorder's log", "") { code ->
                if (code.isNotBlank()) recorder.pair(address, code) { problem ->
                    if (problem.isNotEmpty()) notice("Add a Recorder", problem)
                    else ask("Paired with the recorder", Recordings.host(recorder.address), listOf(Choice("Send It My TV Sources", "It needs your IPTV login, playlist and HDHomeRun address to record. Not needed if another device sent the same ones.", ::sendSources),
                        Choice("Not Now", "You can do this later in Settings, under Recorder.")))
                }
            }
        }
    }
    private fun sendSources() = recorder.post("/sources", store.sourcesForRecorder()) { tell(it); if (it.isEmpty()) main.postDelayed({ recorder.refresh() }, 8000) }
    private fun zap(by: Int) {
        if (rows.isEmpty()) return
        val at = rows.indexOfFirst { it.id == current }
        tune(rows[if (at < 0) 0 else (at + by).mod(rows.size)].id, 400)
    }

    // ---- sleep timer, reminders and the questions they ask

    private var sleepChoice = 0; private var sleepAt = 0L; private var warned = 0L // minutes, or -1 for the end of the programme
    private fun setSleep(minutes: Int) {
        sleepChoice = minutes
        sleepAt = when { minutes == 0 -> 0; minutes < 0 -> store.find(current)?.let { airing(it) }?.stop ?: 0; else -> now() + minutes * 60 }
        questions.removeAll { it.kind == "sleep" }
    }
    private fun stepSleep(by: Int) {
        val all = listOf(0, 15, 30, 45, 60, 90, 120) + if (store.find(current)?.let { airing(it) } != null) listOf(-1) else emptyList()
        setSleep(all[(all.indexOf(sleepChoice).coerceAtLeast(0) + by).mod(all.size)])
    }
    private fun sleepText() = if (sleepAt == 0L) "Off" else if (sleepChoice < 0) "End of programme, ${clock(sleepAt)}" else "$sleepChoice min, at ${clock(sleepAt)}"

    private val questions = ArrayList<Question>()
    private var asked: Question? = null; private var askedFor = 0L; private var left = 0; private var yes = true
    private fun answer(ok: Boolean) { val q = asked ?: return; asked = null; questions.remove(q); if (ok) q.accept(); invalidate() }
    private var pausedFor = 0
    private fun everySecond() {
        pausedFor = if (tv.paused && page == "watch") pausedFor + 1 else 0
        if (film != null && tv.state == Tv.State.PLAYING && ++unsaved >= 30) { unsaved = 0; savePlace() }
        if (sleepAt > 0) {
            val rest = sleepAt - now()
            if (rest <= 0) {
                setSleep(0)
                if (tv.active || pending) { main.removeCallbacks(open); pending = false; tv.stop(); slept = true; show("watch") }
            } else if (rest <= 60 && warned != sleepAt && tv.active) {
                warned = sleepAt
                questions += Question("sleep", "Sleep timer", "TV stops in a minute", "", "Keep Watching", "OK", rest.toInt()) { setSleep(0) }
            }
        }
        // While the app is away, or something is being typed, they wait.
        if (!hasWindowFocus() || visibility != VISIBLE) return
        for (r in store.takeDue()) {
            if (r.source == store.source && r.channel == current && tv.active) continue // already there
            questions += Question("reminder", (if (r.start > now()) "Starting now" else "Started at ${clock(r.start)}") + " on ${r.number}  ${r.name}", r.title, r.subtitle, "Watch", "Dismiss", 60) {
                if (r.source == store.source) watch(r.channel) else { store.switchTo(r.source); wanted = r.channel }
            }
        }
        val q = questions.firstOrNull()
        if (q !== asked) { asked = q; if (q != null) { left = q.seconds; yes = true; askedFor = SystemClock.uptimeMillis() }; invalidate() }
        else if (q != null && --left <= 0) answer(false)
    }
    private var unsaved = 0
    private fun keyQuestion(k: Int, first: Boolean) {
        if (!first || SystemClock.uptimeMillis() - askedFor < 700) return // a press meant for something else
        when (k) {
            KeyEvent.KEYCODE_DPAD_LEFT -> yes = true
            KeyEvent.KEYCODE_DPAD_RIGHT -> yes = false
            KeyEvent.KEYCODE_DPAD_CENTER -> answer(yes)
            KeyEvent.KEYCODE_BACK -> answer(false)
        }
        invalidate()
    }

    // A menu that was left open gives way to the moving picture.
    private val idle = Runnable { if (tv.state == Tv.State.PLAYING && page != "login") { options = false; if (page != "watch") show("watch") else invalidate() }; touched() }
    fun touched() { main.removeCallbacks(idle); main.postDelayed(idle, 300000) }

    // ---- the remote

    override fun onKeyDown(code: Int, e: KeyEvent): Boolean {
        touched()
        val first = e.repeatCount == 0
        val k = when (code) {
            KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER, KeyEvent.KEYCODE_BUTTON_A -> KeyEvent.KEYCODE_DPAD_CENTER
            KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_BUTTON_B -> KeyEvent.KEYCODE_BACK
            KeyEvent.KEYCODE_BUTTON_L1 -> KeyEvent.KEYCODE_MEDIA_REWIND
            KeyEvent.KEYCODE_BUTTON_R1 -> KeyEvent.KEYCODE_MEDIA_FAST_FORWARD
            KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_MEDIA_PLAY, KeyEvent.KEYCODE_MEDIA_PAUSE -> KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE
            KeyEvent.KEYCODE_BUTTON_START -> KeyEvent.KEYCODE_MENU
            else -> code
        }
        if (pausedFor >= DIM) { if (k !in VOLUME) { pausedFor = 0; swallowed = k; flash(); return true } } else if (first) swallowed = 0
        pausedFor = 0
        if (swallowed == k) return true
        if (asked != null && k !in VOLUME) { pressed = false; keyQuestion(k, first); return true }
        // OK acts when it is let go, because holding it does something else.
        if (k == KeyEvent.KEYCODE_DPAD_CENTER) {
            if (first) { pressed = true; held = false } else if (pressed && !held && (e.isLongPress || e.eventTime - e.downTime > 450)) { held = true; hold(); invalidate() }
            return true
        }
        return act(k, first, e.repeatCount) || super.onKeyDown(code, e)
    }
    private var pressed = false; private var held = false; private var swallowed = 0
    private fun hold() {
        if (sheet != null) return
        when {
            page == "watch" -> if (!options) { options = true; option = 0 }
            zone != "list" -> {}
            page == "browse" -> if (listsHits) hits.getOrNull(hit)?.let(::offerHit) else offerRow()
            page == "guide" -> rows.getOrNull(row)?.let { offer(store.source, it.id, chosen()) }
            page == "recordings" -> recOptions()
            hiding -> store.showAll()
        }
    }
    private fun act(k: Int, first: Boolean, repeat: Int): Boolean {
        val s = sheet
        if (s != null) {
            when (k) {
                KeyEvent.KEYCODE_DPAD_DOWN -> sheetAt = minOf(s.items.size - 1, sheetAt + 1)
                KeyEvent.KEYCODE_DPAD_UP -> sheetAt = maxOf(0, sheetAt - 1)
                KeyEvent.KEYCODE_DPAD_CENTER -> { sheet = null; s.items[sheetAt].act() }
                KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_MENU -> if (first) sheet = null
                in VOLUME -> return false
            }
            invalidate(); return true
        }
        if (k == KeyEvent.KEYCODE_BACK || k == KeyEvent.KEYCODE_MENU || k == KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE) if (!first) return true
        if (k == KeyEvent.KEYCODE_GUIDE) { if (first) show(if (page == "guide") "browse" else "guide"); return true }
        val done = when {
            page == "watch" -> keyWatch(k, repeat)
            zone == "rail" -> keyRail(k, first)
            page == "browse" -> if (zone == "chips") keyChips(k) else if (listsHits) keyHits(k, first) else keyList(k, first)
            page == "guide" -> keyGuide(k, first)
            page == "recordings" -> keyRecordings(k, first)
            hiding -> keyHide(k)
            else -> keySettings(k)
        } || keyMenu(k)
        invalidate()
        return done
    }
    // Anything taken on the way down is taken on the way up too, or the system would act on it.
    override fun onKeyUp(code: Int, e: KeyEvent): Boolean {
        if (code in OKS) { val tap = pressed && !held && asked == null; pressed = false; if (tap) act(KeyEvent.KEYCODE_DPAD_CENTER, true, 0); return true }
        return code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_ESCAPE || super.onKeyUp(code, e)
    }

    private fun keyMenu(k: Int): Boolean {
        when (k) {
            KeyEvent.KEYCODE_BACK -> if (onTv) show("watch") else if (zone != "rail") { zone = "rail" } else host.quit()
            KeyEvent.KEYCODE_MENU -> show(if (page == "settings") "browse" else "settings")
            else -> return false
        }
        return true
    }
    private fun keyRail(k: Int, first: Boolean): Boolean {
        val at = PAGES.indexOfFirst { it.first == page }
        when (k) {
            KeyEvent.KEYCODE_DPAD_CENTER -> if (quitting) host.quit() else show(page)
            KeyEvent.KEYCODE_DPAD_RIGHT -> show(page)
            KeyEvent.KEYCODE_DPAD_DOWN -> if (!quitting) { if (at < PAGES.size - 1) show(PAGES[at + 1].first, false) else if (first) quitting = true }
            KeyEvent.KEYCODE_DPAD_UP -> if (quitting) quitting = false else if (at > 0) show(PAGES[at - 1].first, false)
            KeyEvent.KEYCODE_DPAD_LEFT -> {}
            else -> return false
        }
        return true
    }
    private fun keyChips(k: Int): Boolean {
        val all = chips(); chip = chip.coerceIn(0, all.size - 1)
        when (k) {
            KeyEvent.KEYCODE_DPAD_LEFT -> if (chip == 0) zone = "rail" else chip--
            KeyEvent.KEYCODE_DPAD_RIGHT -> if (chip < all.size - 1) chip++
            KeyEvent.KEYCODE_DPAD_DOWN -> if (!nothing()) zone = "list"
            KeyEvent.KEYCODE_DPAD_UP -> {}
            KeyEvent.KEYCODE_DPAD_CENTER -> when (all[chip].id) {
                "source" -> store.sources.let { s -> store.switchTo(s[(s.indexOfFirst { it.id == store.source } + 1) % s.size].id) }
                "search" -> host.ask("Search channels and programmes", search) { search = it.trim(); choose(if (search.isEmpty()) "" else "search") }
                else -> choose(all[chip].id)
            }
            else -> return group(k)
        }
        return true
    }
    private fun group(k: Int): Boolean {
        val by = when (k) { KeyEvent.KEYCODE_MEDIA_FAST_FORWARD -> 1; KeyEvent.KEYCODE_MEDIA_REWIND -> -1; else -> return false }
        val stops = chips().filter { it.id != "search" && it.id != "source" }
        choose(stops[(stops.indexOfFirst { it.id == category }.coerceAtLeast(0) + by).mod(stops.size)].id)
        return true
    }
    private fun favourite() { rows.getOrNull(row)?.let { store.toggleFavourite(it.id) }; if (rows.isEmpty() && page == "browse") zone = "chips" }
    private fun keyList(k: Int, first: Boolean): Boolean {
        when (k) {
            KeyEvent.KEYCODE_DPAD_CENTER -> rows.getOrNull(row)?.let { watch(it.id) }
            KeyEvent.KEYCODE_DPAD_LEFT -> zone = "rail"
            KeyEvent.KEYCODE_DPAD_RIGHT -> {}
            KeyEvent.KEYCODE_DPAD_DOWN -> step(1)
            KeyEvent.KEYCODE_DPAD_UP -> if (row > 0) step(-1) else if (first) { zone = "chips"; chip = chips().indexOfFirst { it.id == category }.coerceAtLeast(0) }
            KeyEvent.KEYCODE_CHANNEL_DOWN -> step(5); KeyEvent.KEYCODE_CHANNEL_UP -> step(-5)
            KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> favourite()
            else -> return group(k)
        }
        return true
    }
    private fun later(e: Entry?) = e != null && e.start > now()
    private fun keyHits(k: Int, first: Boolean): Boolean {
        val e = hits.getOrNull(hit)
        when (k) {
            KeyEvent.KEYCODE_DPAD_CENTER -> if (e != null) {
                if (later(e)) offerHit(e) else if (e.source == store.source) watch(e.channel) else { store.switchTo(e.source); wanted = e.channel }
            }
            KeyEvent.KEYCODE_DPAD_LEFT -> zone = "rail"
            KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> {}
            KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_CHANNEL_DOWN -> { hit = (hit + if (k == KeyEvent.KEYCODE_DPAD_DOWN) 1 else 5).coerceIn(0, maxOf(0, hits.size - 1)); aimHits() }
            KeyEvent.KEYCODE_CHANNEL_UP -> { hit = maxOf(0, hit - 5); aimHits() }
            KeyEvent.KEYCODE_DPAD_UP -> if (hit > 0) { hit--; aimHits() } else if (first) { zone = "chips"; chip = chips().indexOfFirst { it.id == category }.coerceAtLeast(0) }
            else -> return group(k)
        }
        return true
    }
    private fun keyHide(k: Int): Boolean {
        val all = store.channels
        when (k) {
            KeyEvent.KEYCODE_DPAD_CENTER -> all.getOrNull(hideRow)?.let { store.toggleHidden(it.id) }
            KeyEvent.KEYCODE_DPAD_DOWN -> hideRow++; KeyEvent.KEYCODE_DPAD_UP -> hideRow--
            KeyEvent.KEYCODE_MEDIA_FAST_FORWARD, KeyEvent.KEYCODE_CHANNEL_DOWN -> hideRow += 7
            KeyEvent.KEYCODE_MEDIA_REWIND, KeyEvent.KEYCODE_CHANNEL_UP -> hideRow -= 7
            KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> store.showAll()
            KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_DPAD_LEFT -> hiding = false
            else -> return k != KeyEvent.KEYCODE_MENU
        }
        hideRow = hideRow.coerceIn(0, maxOf(0, all.size - 1))
        hideScroll.goal = (hideRow * GROW + GROW / 2 - HIDE_H / 2).coerceIn(0f, maxOf(0f, all.size * GROW - HIDE_H))
        return true
    }
    private fun chosen(): Programme? { val l = store.programmes(rows.getOrNull(row) ?: return null); val i = l.indexAt(cursor); return if (i < 0) null else l[i] }
    private fun moveTo(t: Long) {
        cursor = maxOf(now(), t)
        if (cursor >= from + SPAN) from = slot(cursor) - SPAN + 3600 else if (cursor < from) from = slot(cursor)
    }
    private fun keyGuide(k: Int, first: Boolean): Boolean {
        val p = chosen()
        when (k) {
            KeyEvent.KEYCODE_DPAD_CENTER -> rows.getOrNull(row)?.let { if (p != null && p.start > now()) offer(store.source, it.id, p) else watch(it.id) }
            KeyEvent.KEYCODE_DPAD_RIGHT -> moveTo(minOf(p?.stop ?: (cursor + 1800), now() + 3 * 86400))
            KeyEvent.KEYCODE_DPAD_LEFT -> if ((p?.start ?: cursor) <= now()) { if (first) zone = "rail" } else moveTo(if (p != null) p.start - 1 else cursor - 1800)
            KeyEvent.KEYCODE_DPAD_DOWN -> step(1); KeyEvent.KEYCODE_DPAD_UP -> step(-1)
            KeyEvent.KEYCODE_CHANNEL_DOWN -> step(7); KeyEvent.KEYCODE_CHANNEL_UP -> step(-7)
            KeyEvent.KEYCODE_MEDIA_FAST_FORWARD -> moveTo(minOf(cursor + SPAN, now() + 3 * 86400)); KeyEvent.KEYCODE_MEDIA_REWIND -> moveTo(cursor - SPAN)
            KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> favourite()
            KeyEvent.KEYCODE_MENU -> { cursor = now(); from = slot(cursor) }
            else -> return false
        }
        return true
    }
    private fun keySettings(k: Int): Boolean {
        val all = settings(); setting = setting.coerceIn(0, all.size - 1)
        when (k) {
            KeyEvent.KEYCODE_DPAD_DOWN -> if (setting < all.size - 1) setting++
            KeyEvent.KEYCODE_DPAD_UP -> if (setting > 0) setting--
            KeyEvent.KEYCODE_DPAD_CENTER -> all[setting].act(1)
            KeyEvent.KEYCODE_DPAD_RIGHT -> if (all[setting].value != null) all[setting].act(1)
            KeyEvent.KEYCODE_DPAD_LEFT -> if (all[setting].value != null) all[setting].act(-1) else zone = "rail"
            else -> return false
        }
        setScroll.goal = (setting * 70f - 200).coerceIn(0f, maxOf(0f, settings().size * 70f - 440))
        return true
    }
    private fun keyWatch(k: Int, repeat: Int): Boolean {
        if (options) {
            val all = watchOptions(); option = option.coerceIn(0, all.size - 1)
            when (k) {
                KeyEvent.KEYCODE_DPAD_UP -> option = maxOf(0, option - 1); KeyEvent.KEYCODE_DPAD_DOWN -> option = minOf(all.size - 1, option + 1)
                KeyEvent.KEYCODE_DPAD_LEFT -> if (all[option].value != null) all[option].act(-1)
                KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_DPAD_CENTER -> all[option].act(1)
                KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_MENU -> options = false
                else -> return false
            }
            return true
        }
        fun jump(way: Int) { if (repeat % 4 == 0) { tv.jump(way * if (repeat > 24) 120000L else 30000L); steering = true; flash() } } // faster the longer it is held
        fun toggle() { tv.pause(!tv.paused); steering = true; flash() }
        if (tv.rewindable) when (k) {
            KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> { toggle(); return true }
            KeyEvent.KEYCODE_MEDIA_REWIND -> { jump(-1); return true }
            KeyEvent.KEYCODE_MEDIA_FAST_FORWARD -> if (!tv.live) { jump(1); return true }
        }
        if (film != null) {
            when (k) {
                KeyEvent.KEYCODE_DPAD_CENTER -> if (!tv.active) { slept = false; resume() } else toggle()
                KeyEvent.KEYCODE_DPAD_LEFT -> jump(-1); KeyEvent.KEYCODE_DPAD_RIGHT -> jump(1)
                KeyEvent.KEYCODE_BACK -> endFilm()
                KeyEvent.KEYCODE_MENU -> { options = true; option = 0 }
                KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN -> if (banner && !tv.paused) { main.removeCallbacks(hide); banner = false } else flash()
                else -> return false
            }
            return true
        }
        if (steering && tv.rewindable) when (k) {
            KeyEvent.KEYCODE_DPAD_CENTER -> { toggle(); return true }
            KeyEvent.KEYCODE_DPAD_LEFT -> { jump(-1); return true }
            KeyEvent.KEYCODE_DPAD_RIGHT -> { jump(1); return true }
            KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_UP -> if (!tv.live) { tv.goLive(); flash(); return true } else steering = false
            KeyEvent.KEYCODE_BACK -> { if (tv.paused) tv.pause(false); steering = false; main.removeCallbacks(hide); banner = false; return true }
        }
        when (k) {
            KeyEvent.KEYCODE_DPAD_CENTER -> if (!tv.active) { slept = false; tv.retry() } else if (tv.rewindable) { steering = true; flash() } else if (banner) { main.removeCallbacks(hide); banner = false } else flash()
            KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_CHANNEL_UP -> zap(1)
            KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_CHANNEL_DOWN -> zap(-1)
            KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_BACK -> show("browse")
            KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_MENU -> { options = true; option = 0 }
            KeyEvent.KEYCODE_MEDIA_REWIND, KeyEvent.KEYCODE_LAST_CHANNEL -> lastChannel()
            KeyEvent.KEYCODE_MEDIA_FAST_FORWARD -> show("guide")
            KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> flash()
            else -> return false
        }
        return true
    }
    private fun label(t: List<Tv.Track>, none: String) = if (t.isEmpty()) none else t.firstOrNull { it.selected }?.name ?: "Off"
    private fun lastChannel() { store.recent.firstOrNull { it != current }?.let { tune(it, 0) } }
    private fun watchOptions(): List<Item> = buildList {
        add(Item("Audio", "", label(tv.tracks(C.TRACK_TYPE_AUDIO), "None")) { change(C.TRACK_TYPE_AUDIO, it) })
        add(Item("Subtitles", "", label(tv.tracks(C.TRACK_TYPE_TEXT), "None on this " + if (film == null) "channel" else "recording")) { change(C.TRACK_TYPE_TEXT, it) })
        add(Item("Picture", "", listOf("Fit", "Zoom", "Stretch")[tv.picture]) { tv.picture = (tv.picture + it).mod(3) })
        add(Item("Sleep Timer", "", sleepText(), act = ::stepSleep))
        if (film == null) {
            if (recorder.active) add(Item(if (recorder.on(store.source, current) == null) "Record" else "Recording now", "") { options = false; recordNow() })
            add(Item(if (current in store.favourites) "Remove from Favourites" else "Add to Favourites", "") { store.toggleFavourite(current); flash() })
            if (store.recent.any { it != current }) add(Item("Last Channel", "") { options = false; lastChannel() })
        }
    }
    private fun change(type: Int, by: Int) {
        val t = tv.tracks(type)
        if (t.isEmpty()) return
        val next = (t.indexOfFirst { it.selected } + 1 + by).mod(t.size + 1) // 0 is off
        if (next == 0) tv.off(type) else t[next - 1].pick()
    }

    private fun settings(): List<Item> = buildList {
        val s = store.sources
        fun turn(by: Int) = store.switchTo(s[(s.indexOfFirst { it.id == store.source } + by).mod(s.size)].id)
        if (s.size > 1) add(Item("TV Source", if (store.source == "hdhr") "Watching ${store.tunerInfo}." else "Each source has its own favourites and recent channels.", (s.firstOrNull { it.id == store.source } ?: s[0]).name, act = ::turn))
        add(Item("Start with Last Channel", "Goes straight to TV when the app opens.", on = store.resumeLast) { store.resumeLast = !store.resumeLast })
        add(Item("Match Film Frame Rate", "Switches the TV to 24 Hz for films and series made at that rate, so motion is even. " + if (tv.filmModes) "The screen may go black for a moment when a channel starts." else "This device isn't offering 24 Hz to apps at the moment, so it has no effect yet. Look for Match Original Frame Rate in its display settings.", on = store.matchFilm) {
            store.matchFilm = !store.matchFilm; tv.matchFilm = store.matchFilm; if (store.matchFilm && tv.active) tv.retry() })
        add(Item("Rewind Space", listOf("The last minute or so can be played again. Uses memory only.", "Once you pause or rewind, everything from then on is kept on this device, for up to a few hours, until you change channel.",
            "Everything is kept on this device from the moment you tune in. This wears its storage out faster.")[store.rewind.coerceIn(0, 2)] + " Applies from the next channel change.", listOf("Memory", "When Paused", "Always")[store.rewind.coerceIn(0, 2)]) { store.rewind = (store.rewind + it).mod(3); tv.rewind = Tv.Rewind.entries[store.rewind] })
        if (recorder.active) add(Item("Recorder", recorder.info + "\nIt records everything you choose, also while this device is off.") { setUpRecorder() })
        if (recorder.active && recorder.reached) add(Item("Convert Recordings", if (recorder.state.convert) "New recordings become MP4 files once they are finished, or MKV if the channel's format doesn't fit into MP4. Picture and sound stay the same."
            else "Recordings stay as the channel sent them, in TS files.", if (recorder.state.convert) "MP4" else "Off") { recorder.post("/settings", JSONObject().put("convert", !recorder.state.convert), ::tell) })
        if (!recorder.active) add(Item("Add a Recorder", "Zapframe Recorder runs on a server, such as Unraid, and records while your devices are off." + if (recorder.found.isEmpty()) "" else "\nThere is one at ${Recordings.host(recorder.found)}.") { setUpRecorder() })
        if (store.source == "iptv") add(Item("Stream Format", "MPEG-TS starts faster. The other one is tried automatically if a channel keeps failing. Applies from the next channel change.", if (store.format == "ts") "MPEG-TS" else "HLS") { store.format = if (store.format == "ts") "m3u8" else "ts" })
        if (store.channels.isNotEmpty()) add(Item("Hide Channels", "Leave out the channels you don't watch." + if (store.hidden.isEmpty()) "" else " ${store.channels.size - store.shown.size} hidden now.") {
            hiding = true; hideRow = store.channels.indexOfFirst { it.id == current }.coerceAtLeast(0)
            hideScroll.jump((hideRow * GROW + GROW / 2 - HIDE_H / 2).coerceIn(0f, maxOf(0f, store.channels.size * GROW - HIDE_H))) })
        add(Item(if (store.busy) "Refreshing…" else "Refresh Channels and Guide", listOf(store.error.ifEmpty { store.guideStatus }, "Version ${BuildInfo.VERSION}" + if (tv.info.isEmpty()) "" else "  ·  Now playing: ${tv.info}").filter { it.isNotEmpty() }.joinToString("\n")) { if (!store.busy) store.reload() })
        add(Item(if (store.server.isEmpty()) "Add an IPTV Server" else "Change Server or Login", if (store.server.isEmpty()) "Sign in to an Xtream Codes server." else "${store.user} on ${store.server}") { host.login(false) })
        add(Item(if (store.playlist.isEmpty()) "Add an M3U Playlist" else "Change M3U Playlist", "Live channels from a playlist's address on the web or your network.") { host.login(true) })
        if (store.tuner.isEmpty()) add(Item("Add an HDHomeRun", "None was found on this network, but you can enter its address." + if (store.error.isEmpty()) "" else "\n${store.error}") { host.ask("HDHomeRun address", "") { store.addTuner(it) } })
        if (store.server.isNotEmpty()) add(Item("Sign Out of IPTV", "Removes the saved login from this device.") { store.signOut() })
        if (store.playlist.isNotEmpty()) add(Item("Remove M3U Playlist", "Removes its address, favourites and recent channels from this device.") { store.removePlaylist() })
    }

    // ---- drawing

    override fun onDraw(canvas: Canvas) {
        pen.canvas = canvas
        val k = minOf(width / 1280f, height / 720f)
        canvas.save(); canvas.translate((width - 1280 * k) / 2, (height - 720 * k) / 2); canvas.scale(k, k)
        when {
            page == "login" -> {}
            page == "watch" -> drawWatch()
            else -> drawMenu(canvas)
        }
        if (sheet != null) drawSheet()
        if (pausedFor >= DIM) dim(canvas)
        if (page != "login") drawQuestion()
        canvas.restore()
    }
    private fun drawMenu(canvas: Canvas) = with(pen) {
        // Dims the picture around the menu only: painting under it as well costs an old stick its smooth scrolling.
        val shade = 0x80000000.toInt()
        box(0f, 0f, 1280f, 32f, 0f, shade); box(0f, 688f, 1280f, 32f, 0f, shade); box(0f, 32f, 32f, 656f, 0f, shade); box(1248f, 32f, 32f, 656f, 0f, shade)
        box(20f, 20f, 1240f, 680f, 40f, Theme.container)
        PAGES.forEachIndexed { i, (id, name, icon) -> entry(44f + i * 88, name, icon, page == id && !quitting) }
        entry(44f + 88 * PAGES.size, "Quit", "power", quitting)
        box(144f, 34f, 1102f, 652f, 30f, Theme.surface)
        when (page) { "browse" -> drawBrowse(); "guide" -> drawGuide(); "recordings" -> drawRecordings(); "settings" -> if (hiding) drawHide() else drawSettings() }
        val tvHint = if (onTv) listOf("Back" to "Back to TV") else emptyList()
        hints(170f, 658f, if (zone == "rail" && quitting) listOf("OK" to "Quit") + tvHint else when (page) {
            "browse" -> if (listsHits) hits.getOrNull(hit).let { e -> listOf("OK" to if (!later(e)) "Watch" else "Choose", "Hold OK" to "Options", "rew ff" to "Group") } + tvHint
                else listOf("OK" to "Watch", "Hold OK" to "Options", "pp" to "Favourite", "rew ff" to "Group") + tvHint
            "guide" -> listOf("OK" to rows.getOrNull(row).let { c -> val p = chosen(); if (c == null || p == null || p.start <= now()) "Watch channel" else "Record or remind" }, "Hold OK" to "Options", "rew ff" to "2 hours", "menu" to "Now") + tvHint
            "recordings" -> (if (!recorder.active) listOf("OK" to "Add a recorder") else if (zone == "list" && tab == 0 && done().getOrNull(rec)?.state == Recording.State.DONE) listOf("OK" to "Play", "Hold OK" to "Options") else listOf("OK" to "Options")) + tvHint
            else -> if (hiding) listOf("OK" to "Hide or show", "rew ff" to "Page", "Hold OK" to "Show all", "Back" to "Done") else listOf("OK" to "Change") + tvHint
        })
        text(clock(now()), 1218f, 658f, 19f, Theme.text, true, align = 1f)
    }
    private fun entry(y: Float, name: String, icon: String, on: Boolean) = with(pen) {
        box(44f, y + 6, 76f, 44f, 22f, if (on) Theme.secondary else 0, on && zone == "rail")
        icon(if (on) icon + "_fill1" else icon, 82f, y + 28, 28f, if (on) Theme.secondaryInk else Theme.dim)
        text(name, 82f, y + 66, 17f, if (on) Theme.text else Theme.dim, true, align = 0.5f)
    }
    private fun hints(x0: Float, cy: Float, all: List<Pair<String, String>>) = with(pen) {
        var x = x0
        for ((key, what) in all) {
            val drawn = key[0].isLowerCase()
            val keys = if (drawn) key.split(' ') else listOf(key)
            for (one in keys) {
                val w = if (drawn) 30f else width(one, 15f, true) + 20
                box(x, cy - 13, w, 26f, 13f, Theme.high)
                if (drawn) icon(one, x + 15, cy, 20f, Theme.text) else text(one, x + 10, cy, 15f, Theme.text, true)
                x += w + 4
            }
            x += 4; text(what, x, cy, 16f, Theme.dim); x += width(what, 16f) + 22
        }
    }
    private fun drawBrowse() = with(pen) {
        val all = chips(); val here = zone == "chips"
        var x = 0f; val widths = all.map { width(it.name, 18f, true).coerceAtMost(260f) + if (it.icon.isNotEmpty() || it.id == category) 62 else 38 }
        val at = if (here) chip.coerceIn(0, all.size - 1) else all.indexOfFirst { it.id == category }.coerceAtLeast(0)
        val left = widths.take(at).sum() + at * 10
        chipScroll.goal = (left - 400).coerceIn(0f, maxOf(0f, widths.sum() + (all.size - 1) * 10 - 1054))
        val off = chipScroll.step()
        clip(168f, 56f, 1054f, 52f) {
            all.forEachIndexed { i, c ->
                val on = c.id == category; val w = widths[i]; val cx = 168 + x - off
                if (cx < 1222 && cx + w > 168) {
                    val focus = here && i == at
                    box(cx, 58f, w, 46f, 14f, if (focus) Theme.primary else if (on) Theme.secondary else Theme.high)
                    val ink = if (focus) Theme.ink else if (on) Theme.secondaryInk else Theme.dim
                    val icon = if (on) "check" else c.icon
                    if (icon.isNotEmpty()) icon(icon, cx + 26, 81f, 22f, ink)
                    text(c.name, cx + if (icon.isEmpty()) 19 else 44, 81f, 18f, ink, true, 262f)
                }
                x += w + 10
            }
        }
        if (listsHits) { drawHits(); return@with }
        text("${rows.size} channel${if (rows.size == 1) "" else "s"} · ${store.guideStatus.ifEmpty { "No guide yet" }}", 168f, 124f, 16f, Theme.dim, most = 1000f)
        if (rows.isEmpty()) {
            block(when {
                store.busy -> "Loading channels…"
                store.error.isNotEmpty() -> store.error + "\nUse Refresh in Settings to try again."
                store.source.isEmpty() -> "Looking for an HDHomeRun on your network…\nTo use IPTV or a playlist, add it in Settings."
                category == "favourites" -> "No favourites yet. Hold OK on a channel to add it."
                category == "recent" -> "Channels you watch will show up here."
                else -> "No channels match."
            }, 295f, 340f, 800f, 21f, Theme.dim, centre = true)
            return@with
        }
        val top = listScroll.step(); val focus = zone == "list"
        clip(168f, LIST_Y, 610f, LIST_H) {
            for (i in floor(top / ROW).toInt().coerceAtLeast(0)..minOf(rows.size - 1, floor((top + LIST_H) / ROW).toInt())) {
                val c = rows[i]; val y = LIST_Y + i * ROW - top; val on = c.id == current
                box(168f, y, 610f, 84f, 22f, if (on) Theme.secondary else Theme.high, i == row && focus)
                box(180f, y + 12, 84f, 60f, 12f, Theme.surface); logo(logos[c.logo], c.number, 186f, y + 18, 72f, 48f)
                val fav = c.id in store.favourites; val most = 470f - (if (fav) 30 else 0) - (if (on) 30 else 0)
                text("${c.number}  ${c.name}", 280f, y + 22, 20f, if (on) Theme.secondaryInk else Theme.text, true, most)
                val p = airing(c); val next = if (p == null) coming(c, 1).firstOrNull() else null
                text(p?.title ?: next?.let { clock(it.start) + "  " + it.title } ?: "No guide information", 280f, y + 48, 16f, Theme.dim, most = most)
                if (p != null) bar(280f, y + 67, most, part(p))
                var bx = 754f
                if (on) { icon("play_arrow_fill1", bx, y + 42, 24f, Theme.primary); bx -= 28 }
                if (fav) icon("star_fill1", bx, y + 42, 22f, Theme.dim)
            }
        }
        if (rows.size * ROW > LIST_H) { val h = maxOf(40f, LIST_H * LIST_H / (rows.size * ROW)); box(783f, LIST_Y + (LIST_H - h) * top / (rows.size * ROW - LIST_H), 4f, h, 2f, Theme.outline) }
        val c = rows.getOrNull(row) ?: return@with; val p = airing(c)
        box(794f, LIST_Y, 428f, LIST_H, 28f, Theme.low)
        clip(794f, LIST_Y, 428f, LIST_H - 8) {
            val b = logos[c.logo]; val w = if (b == null) 40f else minOf(96f, 72f * b.width / b.height)
            logo(b, c.number, 818f, LIST_Y + 22, w, 72f)
            var y = LIST_Y + 106
            y += block(p?.title ?: c.name, 818f, y, 380f, 26f, Theme.text, true, 3) + 8
            if (p != null) { text(span(p), 818f, y + 11, 17f, Theme.primary); y += 32 }
            y += block(listOf(p?.episodeLine ?: "", p?.desc ?: "").filter { it.isNotEmpty() }.joinToString("\n"), 818f, y, 380f, 17f, Theme.dim, lines = 6) + 16
            val next = coming(c, 4)
            if (next.isNotEmpty() && y < LIST_Y + LIST_H - 60) {
                text("Coming up", 818f, y + 10, 17f, Theme.primary, true); y += 36
                for (n in next) { if (y > LIST_Y + LIST_H - 30) break; text(clock(n.start), 818f, y + 8, 16f, Theme.dim); text(n.title, 906f, y + 8, 17f, Theme.text, most = 292f); y += 30 }
            }
        }
    }
    private fun starts(t: Long) = if (DateUtils.isToday(t * 1000)) clock(t) else DateUtils.formatDateTime(context, t * 1000, DateUtils.FORMAT_SHOW_WEEKDAY or DateUtils.FORMAT_ABBREV_WEEKDAY or DateUtils.FORMAT_SHOW_TIME)
    private fun whenOn(e: Entry) = if (e.start == 0L) "" else if (later(e)) starts(e.start) else "On now, until ${clock(e.stop)}"
    private fun drawHits() = with(pen) {
        val found = category == "search"
        text(if (!found) "Zapframe reminds you while it is open, half a minute before the start." else if (finding && hits.isEmpty()) "Searching…"
            else (if (hits.size == 200) "The first 200 results" else "${hits.size} result${if (hits.size == 1) "" else "s"}") + " for “$search”", 168f, 124f, 16f, Theme.dim, most = 1000f)
        if (hits.isEmpty()) { if (!finding) block("Nothing matches.\nThe search covers channels and the guide's programmes.", 295f, 340f, 800f, 21f, Theme.dim, centre = true); return@with }
        val top = hitScroll.step(); val focus = zone == "list"
        clip(168f, LIST_Y, 610f, LIST_H) {
            for (i in floor(top / ROW).toInt().coerceAtLeast(0)..minOf(hits.size - 1, floor((top + LIST_H) / ROW).toInt())) {
                val e = hits[i]; val y = LIST_Y + i * ROW - top; val bell = e.start > 0 && store.reminded(e)
                box(168f, y, 610f, 84f, 22f, Theme.high, i == hit && focus)
                box(180f, y + 12, 84f, 60f, 12f, Theme.surface); logo(logos[e.logo], e.number, 186f, y + 18, 72f, 48f)
                val most = if (bell) 440f else 474f
                text(e.title.ifEmpty { "${e.number}  ${e.name}" }, 280f, y + 28, 20f, Theme.text, true, most)
                text(if (e.start == 0L) "Channel" else listOf(whenOn(e), "${e.number} ${e.name}", e.subtitle).filter { it.isNotEmpty() }.joinToString("  ·  "), 280f, y + 56, 16f, if (e.start == 0L || later(e)) Theme.dim else Theme.primary, most = most)
                if (bell) icon("notifications", 752f, y + 42, 24f, Theme.primary)
            }
        }
        if (hits.size * ROW > LIST_H) { val h = maxOf(40f, LIST_H * LIST_H / (hits.size * ROW)); box(783f, LIST_Y + (LIST_H - h) * top / (hits.size * ROW - LIST_H), 4f, h, 2f, Theme.outline) }
        val e = hits.getOrNull(hit) ?: return@with
        box(794f, LIST_Y, 428f, LIST_H, 28f, Theme.low)
        val b = logos[e.logo]; logo(b, e.number, 818f, LIST_Y + 22, if (b == null) 40f else minOf(96f, 72f * b.width / b.height), 72f)
        var y = LIST_Y + 106
        y += block(e.title.ifEmpty { e.name }, 818f, y, 380f, 26f, Theme.text, true, 3) + 8
        if (e.start > 0) { text(whenOn(e) + if (later(e)) " – ${clock(e.stop)}" else "", 818f, y + 11, 17f, Theme.primary, most = 380f); y += 28 }
        text("${e.number}  ${e.name}", 818f, y + 11, 17f, Theme.primary, most = 380f); y += 34
        block(listOf(e.subtitle, e.desc).filter { it.isNotEmpty() }.joinToString("\n"), 818f, y, 380f, 17f, Theme.dim, lines = 8)
    }
    private fun drawHide() = with(pen) {
        val all = store.channels; val top = hideScroll.step()
        text("Hide Channels", 168f, 76f, 28f, Theme.text, true)
        text("${all.size - store.shown.size} of ${all.size} hidden. They are left out of the lists, the guide and the search.", 168f, 110f, 17f, Theme.dim)
        clip(168f, HIDE_Y, 1054f, HIDE_H) {
            for (i in floor(top / GROW).toInt().coerceAtLeast(0)..minOf(all.size - 1, floor((top + HIDE_H) / GROW).toInt())) {
                val c = all[i]; val y = HIDE_Y + i * GROW - top; val on = c.id !in store.hidden
                box(168f, y, 1054f, 60f, 18f, Theme.high, i == hideRow)
                logo(logos[c.logo], c.number, 184f, y + 8, 64f, 44f)
                text("${c.number}  ${c.name}", 270f, y + 30, 20f, if (on) Theme.text else Theme.faint, true, 800f)
                switch(1144f, y + 14, on)
            }
        }
    }
    private fun switch(x: Float, y: Float, on: Boolean) = with(pen) { box(x, y, 58f, 32f, 16f, if (on) Theme.primary else Theme.outline); box(if (on) x + 30 else x + 4, y + 4, 24f, 24f, 12f, if (on) Theme.ink else Theme.dim) }
    private fun drawQuestion() = with(pen) {
        val q = asked ?: return@with; val h = if (q.more.isEmpty()) 176f else 204f
        box(330f, 32f, 620f, h, 32f, Theme.container, false); box(330f, 32f, 620f, h, 32f, 0, true)
        text(q.title, 356f, 64f, 18f, Theme.primary, true, 568f); text(q.text, 356f, 98f, 25f, Theme.text, true, 568f); text(q.more, 356f, 130f, 17f, Theme.dim, most = 568f)
        val y = 32 + h - 74
        for ((x, name, on) in listOf(Triple(350f, q.yes, yes), Triple(646f, q.no, !yes))) {
            box(x, y, 284f, 54f, 27f, if (on) Theme.primary else Theme.secondary); text(name, x + 142, y + 27, 20f, if (on) Theme.ink else Theme.secondaryInk, true, align = 0.5f)
        }
    }
    private fun drawGuide() = with(pen) {
        val p = chosen(); val t = now(); val grid = 1054f - NAME; val gx = 168 + NAME
        text(p?.title ?: "No guide information", 168f, 74f, 28f, Theme.text, true, 1054f)
        text(DateFormat.format(DateFormat.getBestDateTimePattern(Locale.getDefault(), "EEEEdMMMM"), Date((p?.start ?: cursor) * 1000)).toString() + if (p == null) "" else "  ·  " + span(p), 168f, 106f, 18f, Theme.primary)
        block(if (p == null) store.guideStatus else listOf(p.episodeLine, p.desc).filter { it.isNotEmpty() }.joinToString(" – "), 168f, 124f, 1054f, 17f, Theme.dim, lines = 2)
        for (i in 0..3) text(clock(from + i * 1800), gx + grid * i / 4 + 8, 186f, 16f, Theme.dim)
        val top = guideScroll.step(); val focus = zone == "list"; val bells = store.reminders.filter { it.source == store.source }; val taped = recorder.state.list.filter { it.open && it.source == store.source }
        clip(168f, GUIDE_Y, 1054f, GUIDE_H) {
            for (i in floor(top / GROW).toInt().coerceAtLeast(0)..minOf(rows.size - 1, floor((top + GUIDE_H) / GROW).toInt())) {
                val c = rows[i]; val y = GUIDE_Y + i * GROW - top
                box(168f, y, NAME - 4, 60f, 14f, if (c.id == current) Theme.secondary else Theme.high, i == row && focus && chosen() == null)
                logo(logos[c.logo], c.number, 176f, y + 8, 44f, 44f)
                text(c.number + if (c.id in store.favourites) "  ★" else "", 230f, y + 19, 15f, Theme.dim, most = 150f); text(c.name, 230f, y + 41, 16f, Theme.text, most = 148f)
                val l = store.programmes(c)
                var n = l.indexAt(from); if (n < 0) n = l.indexOfFirst { it.start >= from }
                while (n in l.indices && l[n].start < from + SPAN) {
                    val q = l[n++]; val a = maxOf(q.start, from); val b = minOf(q.stop, from + SPAN)
                    val x = gx + grid * (a - from) / SPAN; val w = maxOf(2f, grid * (b - a) / SPAN - 4)
                    val on = i == row && focus && q.start <= cursor && cursor < q.stop; val live = t in q.start until q.stop
                    box(x, y, w, 60f, minOf(14f, w / 2), if (on) Theme.primary else if (live) Theme.secondary else Theme.high)
                    val red = w > 60 && taped.any { it.channel == c.id && it.programme.start == q.start }
                    val bell = !red && w > 60 && q.start > t && bells.any { it.channel == c.id && it.start == q.start }
                    if (w > 34) text((if (q.start < from) "◂ " else "") + q.title, x + 10, y + 30, 17f, if (on) Theme.ink else if (live) Theme.secondaryInk else Theme.dim, most = w - if (bell || red) 44 else 16)
                    if (red) box(x + w - 26, y + 24, 12f, 12f, 6f, Theme.recording)
                    if (bell) icon("notifications", x + w - 20, y + 30, 20f, if (on) Theme.ink else Theme.primary)
                }
            }
            if (t in from until from + SPAN) canvas.apply { box(gx + grid * (t - from) / SPAN, GUIDE_Y, 2f, GUIDE_H, 0f, 0x8ca0cafd.toInt()) }
        }
    }
    private fun drawSettings() = with(pen) {
        val all = settings(); val at = setting.coerceIn(0, all.size - 1); val top = setScroll.step()
        clip(168f, 56f, 1054f, 440f) {
            all.forEachIndexed { i, s ->
                val y = 58 + i * 70f - top; val on = i == at && zone == "list"; val plain = s.value == null && s.on == null
                box(168f, y, 1054f, 62f, 31f, if (plain) Theme.secondary else 0, on)
                text(s.name, 194f, y + 31, 21f, if (plain) Theme.secondaryInk else Theme.text, true, 640f)
                if (s.value != null) text("‹  ${s.value}  ›", 1196f, y + 31, 20f, Theme.primary, true, 400f, 1f)
                if (s.on != null) switch(1138f, y + 15, s.on)
            }
        }
        block(all[at].note, 194f, 524f, 1000f, 18f, Theme.dim, lines = 4)
    }
    private fun drawSheet() = with(pen) {
        val s = sheet ?: return@with; val words = lines(s.text, 640f, 18f) ; val tall = s.items.map { if (it.note.isEmpty()) 52f else 50f + lines(it.note, 600f, 15f) }
        val h = 70 + words + (if (words > 0) 14 else 0) + tall.sum() + s.items.size * 8 + 18; var y = (720 - h) / 2
        box(0f, 0f, 1280f, 720f, 0f, 0x80000000.toInt()); box(290f, y, 700f, h, 34f, Theme.container)
        text(s.title, 320f, y + 42, 25f, Theme.text, true, 640f); y += 70
        if (words > 0) { block(s.text, 320f, y, 640f, 18f, Theme.primary); y += words + 14 }
        s.items.forEachIndexed { i, c ->
            val on = i == sheetAt; box(308f, y, 664f, tall[i], 26f, if (on) Theme.primary else Theme.secondary)
            text(c.name, 336f, y + 26, 20f, if (on) Theme.ink else Theme.secondaryInk, true, 610f)
            if (c.note.isNotEmpty()) block(c.note, 336f, y + 42, 600f, 15f, if (on) Theme.ink else Theme.secondaryInk)
            y += tall[i] + 8
        }
    }
    /** Paused for long: nearly dark, and what is left moves about, so that nothing burns into the screen. */
    private fun dim(canvas: Canvas) = with(pen) {
        canvas.drawColor(0xf0000000.toInt()); val n = pausedFor / 20
        text("Paused  ·  ${clock(now())}", 200f + n * 173 % 700, 120f + n * 97 % 480, 24f, Theme.faint, true)
    }
    private fun day(t: Long): String = if (DateUtils.isToday(t * 1000)) "Today" else DateUtils.formatDateTime(context, t * 1000, DateUtils.FORMAT_SHOW_WEEKDAY or DateUtils.FORMAT_ABBREV_WEEKDAY or DateUtils.FORMAT_SHOW_DATE or DateUtils.FORMAT_ABBREV_MONTH)
    private fun drawRecordings() = with(pen) {
        val done = done(); val planned = planned(); val series = recorder.state.series; var x = 168f
        (listOf("Recorded", "Scheduled" + if (planned.isEmpty()) "" else " (${planned.size})") + if (series.isEmpty()) emptyList() else listOf("Series")).forEachIndexed { i, name ->
            val on = i == tab; val focus = on && zone == "chips"; val w = width(name, 18f, true) + if (on) 62 else 38
            box(x, 58f, w, 46f, 14f, if (focus) Theme.primary else if (on) Theme.secondary else Theme.high); val ink = if (focus) Theme.ink else if (on) Theme.secondaryInk else Theme.dim
            if (on) icon("check", x + 26, 81f, 22f, ink); text(name, x + if (on) 44 else 19, 81f, 18f, ink, true); x += w + 10
        }
        if (!recorder.active) { block("Recordings are made by Zapframe Recorder, a small program for a server such as Unraid. It records while your devices are off, and every device can play what it has.\n\nPress OK to add it here.", 295f, 280f, 800f, 21f, Theme.dim, centre = true); return@with }
        text(recorder.info, 168f, 124f, 16f, if (recorder.reached) Theme.dim else Theme.error, most = 1000f)
        val n = recRows()
        if (n == 0) { block(when (tab) { 0 -> "Nothing recorded yet. Choose a programme in the guide, or Record in the options while you watch."; 1 -> "Nothing scheduled. Choose a later programme in the guide to record it."; else -> "No series." }, 295f, 340f, 800f, 21f, Theme.dim, centre = true); return@with }
        val top = recScroll.step(); val list = if (tab == 0) done else planned
        clip(168f, LIST_Y, 610f, LIST_H) {
            for (i in floor(top / ROW).toInt().coerceAtLeast(0)..minOf(n - 1, floor((top + LIST_H) / ROW).toInt())) {
                val y = LIST_Y + i * ROW - top; box(168f, y, 610f, 84f, 22f, Theme.high, i == rec && zone == "list")
                if (tab == 2) {
                    val s = series[i]; text(s.title, 190f, y + 28, 20f, Theme.text, true, 560f)
                    text((if (s.onlyNew) "New episodes" else "Every episode") + "  ·  ${planned.count { it.series == s.id }.let { if (it == 0) "none" else "$it" }} scheduled", 190f, y + 56, 16f, Theme.dim, most = 560f)
                    continue
                }
                val r = list[i]; val p = r.programme; val now = r.state == Recording.State.RUNNING
                val state = when (r.state) { Recording.State.RUNNING -> "Recording, until ${clock(p.stop)}"; Recording.State.FINISHING -> "Saving…"; Recording.State.WAITING -> "Waiting for the recordings folder"; Recording.State.FAILED -> "Failed"; Recording.State.PLANNED -> starts(p.start) + "  ·  ${r.number} ${r.name}"; else -> day(p.start) }
                text(p.title, 190f, y + 28, 20f, Theme.text, true, if (now) 530f else 560f)
                text(listOf(state, p.episodeLine, if (r.size > 0) size(r.size) else "").filter { it.isNotEmpty() }.joinToString("  ·  "), 190f, y + 56, 16f, if (r.state == Recording.State.FAILED || (r.problem.isNotEmpty() && r.state != Recording.State.DONE)) Theme.error else if (now) Theme.primary else Theme.dim, most = if (now) 530f else 560f)
                if (now) box(740f, y + 34, 16f, 16f, 8f, Theme.recording)
            }
        }
        if (n * ROW > LIST_H) { val h = maxOf(40f, LIST_H * LIST_H / (n * ROW)); box(783f, LIST_Y + (LIST_H - h) * top / (n * ROW - LIST_H), 4f, h, 2f, Theme.outline) }
        val r = (if (tab == 2) null else list.getOrNull(rec)) ?: return@with; val p = r.programme
        box(794f, LIST_Y, 428f, LIST_H, 28f, Theme.low)
        clip(794f, LIST_Y, 428f, LIST_H - 8) {
            var y = LIST_Y + 24; val b = logos[r.image]
            if (b != null) { val h = minOf(170f, 380f * b.height / b.width); logo(b, "", 818f, y, h * b.width / b.height, h); y += h + 14 }
            y += block(p.title, 818f, y, 380f, 26f, Theme.text, true, 3) + 8
            y += block("${day(p.start)}, ${span(p)}\n${r.number}  ${r.name}" + (if (r.seconds > 0) "\n${maxOf(1, r.seconds / 60)} min, ${size(r.size)}" else "") + (if (r.breaks.isEmpty()) "" else "\n${r.breaks.size} commercial break${if (r.breaks.size == 1) "" else "s"} marked"), 818f, y, 380f, 17f, Theme.primary) + 10
            if (r.problem.isNotEmpty()) y += block(r.problem, 818f, y, 380f, 17f, Theme.error) + 10
            block(listOf(p.episodeLine, p.desc).filter { it.isNotEmpty() }.joinToString("\n"), 818f, y, 380f, 17f, Theme.dim, lines = 7)
        }
    }
    /** The tape or the recording, from its oldest to its newest part. */
    private fun drawTape(x: Float, y: Float, w: Float) = with(pen) {
        val a = tv.oldest; val all = maxOf(1L, tv.newest - a).toFloat(); val part = if (tv.live) 1f else ((tv.place - a) / all).coerceIn(0f, 1f)
        box(x, y - 3, w, 6f, 3f, Theme.outline); box(x, y - 3, w * part, 6f, 3f, Theme.primary)
        film?.breaks?.forEach { (from, to) -> box(x + w * (from * 1000 / all).coerceAtMost(1f), y - 3, w * ((to - from) * 1000 / all).coerceAtMost(1f), 6f, 3f, Theme.advert) }
        box(x + (w - 14) * part, y - 7, 14f, 14f, 7f, Theme.primary)
    }
    private fun drawWatch() = with(pen) {
        val f = film; val c = if (f != null) Channel(0, 0, f.number, f.name, f.image) else store.find(current) ?: return@with
        val playing = tv.state == Tv.State.PLAYING
        if (!playing) {
            val failed = !tv.active && !pending
            text(if (pending) "Tuning…" else when (tv.state) {
                Tv.State.BUFFERING -> "Buffering…"; Tv.State.RECONNECTING -> "Reconnecting… (try ${tv.attempt})"
                Tv.State.FAILED -> if (f != null) "This recording can't be played" else "This channel isn't responding"; Tv.State.STOPPED -> if (slept) "The sleep timer stopped playback" else "Stopped"; else -> "Tuning…"
            }, 640f, 330f, 28f, Theme.text, true, align = 0.5f)
            block(listOf(tv.reason.ifEmpty { if (slow && f == null) "Some channels need a moment to start." else "" }, if (failed) "Press OK to ${if (tv.state == Tv.State.FAILED) "try again" else "watch again"}${if (f != null) "." else ", or change channel."}" else "").filter { it.isNotEmpty() }.joinToString("\n"), 240f, 360f, 800f, 20f, Theme.dim, centre = true)
        }
        slide.goal = if (banner || !playing || tv.paused) 1f else 0f
        val s = slide.step()
        if (s > 0.01f) {
            val y = 720 - 208 * s; val p = if (f != null) f.programme else airing(c); val next = if (f != null) null else coming(c, 1).firstOrNull()
            box(20f, y, 1240f, 188f, 40f, Theme.FLOAT); box(44f, y + 24, 124f, 96f, 22f, Theme.surface); logo(logos[c.logo], c.number, 54f, y + 32, 104f, 80f)
            val red = f == null && recorder.on(store.source, c.id) != null; if (red) box(190f, y + 25, 14f, 14f, 7f, Theme.recording)
            text("${c.number}  ${c.name}" + (if (f != null) "  ·  recorded ${day(f.programme.start).replace("Today", "today")}" else if (c.id in store.favourites) "  ★" else ""), if (red) 212f else 190f, y + 32, 19f, Theme.primary, true, 700f)
            text(p?.title ?: if (next != null) "Between programmes" else "No guide information", 190f, y + 64, 28f, Theme.text, true, 730f)
            val behind = (tv.newest - tv.place) / 1000
            if (f != null || (tv.rewindable && (steering || !tv.live))) {
                drawTape(190f, y + 91, 730f)
                text((if (tv.paused) "Paused   ·   " else "") + if (f != null) "${time(tv.place / 1000)} of ${time(tv.newest / 1000)}" + (if (tv.stillGrowing) ", still recording" else "") + (if (p!!.episodeLine.isEmpty()) "" else "   ·   ${p.episodeLine}")
                    else (if (tv.live) "Live" else "${time(behind)} behind live") + "   ·   ${clock(tv.place / 1000)}   ·   you can go back ${time((tv.place - tv.oldest) / 1000)}", 190f, y + 116, 17f, if (tv.live) Theme.dim else Theme.primary, most = 730f)
            } else if (p != null) { bar(190f, y + 90, 730f, part(p)); text(span(p) + if (p.episodeLine.isEmpty()) "" else "   ·   ${p.episodeLine}", 190f, y + 112, 17f, Theme.dim, most = 730f) }
            text(clock(now()), 964f, y + 34, 24f, Theme.text)
            if (next != null) { text("Next at ${clock(next.start)}", 964f, y + 66, 16f, Theme.primary); text(next.title, 964f, y + 92, 18f, Theme.text, most = 260f) }
            hints(48f, y + 158, if (f != null) listOf("OK" to if (tv.paused) "Play" else "Pause", "◀ ▶" to "30 seconds", "Hold OK" to "Options", "Back" to "Recordings")
                else if (steering && tv.rewindable) listOf("OK" to if (tv.paused) "Play" else "Pause", "◀ ▶" to "30 seconds") + (if (tv.live) emptyList() else listOf("▲▼" to "Go to live")) + listOf("Back" to "Done")
                else listOf("▲▼" to "Channel", "◀" to "List", "OK" to if (tv.rewindable) "Pause, rewind" else "Info", "▶" to "Options", "ff" to "Guide"))
        }
        if (options) {
            val all = watchOptions(); val h = 100f + all.size * 54; val top = 498 - h
            box(748f, top, 500f, h, 32f, Theme.FLOAT); text("Options", 772f, top + 32, 22f, Theme.text, true)
            all.forEachIndexed { i, o ->
                val y = top + 58 + i * 54; val on = i == option; val name = o.name
                if (on) box(762f, y, 472f, 52f, 26f, Theme.primary)
                text(name, 780f, y + 26, 19f, if (on) Theme.ink else Theme.text, true); if (o.value != null) text("‹ ${o.value} ›", 1218f, y + 26, 17f, if (on) Theme.ink else Theme.dim, most = 280f, align = 1f)
            }
            text(tv.info, 772f, 476f, 14f, Theme.dim, most = 452f)
        }
    }

    private companion object {
        const val ROW = 92f; const val LIST_Y = 142f; const val LIST_H = 488f
        const val GROW = 66f; const val GUIDE_Y = 202f; const val GUIDE_H = 428f; const val NAME = 220f; const val SPAN = 7200L
        const val DIM = 180 // seconds paused
        val OKS = setOf(KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER, KeyEvent.KEYCODE_BUTTON_A)
        const val HIDE_Y = 136f; const val HIDE_H = 494f
        val VOLUME = setOf(KeyEvent.KEYCODE_VOLUME_UP, KeyEvent.KEYCODE_VOLUME_DOWN, KeyEvent.KEYCODE_VOLUME_MUTE)
        val PAGES = listOf(Triple("browse", "Channels", "live_tv"), Triple("guide", "Guide", "calendar_view_day"), Triple("recordings", "Recordings", "record"), Triple("settings", "Settings", "settings"))
    }
}
