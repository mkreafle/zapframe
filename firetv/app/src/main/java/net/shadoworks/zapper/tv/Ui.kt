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
import java.util.Date
import java.util.Locale
import kotlin.math.abs
import kotlin.math.floor

/** Every screen, drawn over the picture and worked with the remote. */
class Ui(context: Context, private val store: Store, private val tv: Tv, private val host: Host) : View(context) {
    interface Host { fun ask(title: String, text: String, done: (String) -> Unit); fun login(playlist: Boolean); fun quit() }
    private class Chip(val id: String, val name: String, val icon: String = "")
    private class Question(val kind: String, val title: String, val text: String, val more: String, val yes: String, val no: String, val seconds: Int, val accept: () -> Unit)
    private class Item(val name: String, val note: String, val value: String? = null, val on: Boolean? = null, val act: (Int) -> Unit)

    private val pen = Pen()
    private val main = Handler(Looper.getMainLooper())
    private val logos = Logos(context) { invalidate() }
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
        store.sourceChanged = {
            main.removeCallbacks(open); tv.stop(); current = 0; search = ""; category = ""; chip = 0; row = 0; hits = emptyList(); looked = emptyList(); hiding = false
            if (page == "watch") page = "browse"; zone = if (page == "browse") "list" else zone; refilter(); invalidate()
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
        page = name; options = false; quitting = false; hiding = false
        if (name == "watch") flash()
        else {
            zone = if (!inside) "rail" else if (name == "browse" && nothing()) "chips" else "list"
            when (name) { "browse" -> toCurrent(); "guide" -> { cursor = now(); from = slot(cursor); toCurrent() }; "settings" -> { setting = 0; setScroll.jump(0f) } }
        }
        invalidate()
    }
    private val hide = Runnable { banner = false; invalidate() }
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
    private fun tune(id: Int, delay: Long) { if (store.find(id) == null) return; wanted = 0; slept = false; current = id; pending = true; flash(); main.removeCallbacks(open); main.postDelayed(open, delay) }
    fun watch(id: Int) { if (id != current || !tv.active) tune(id, 0); show("watch") }
    fun resume() { if (current != 0) tune(current, 0) }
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
    private fun everySecond() {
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
        if (asked != null && k !in VOLUME) { keyQuestion(k, first); return true }
        if (k == KeyEvent.KEYCODE_DPAD_CENTER || k == KeyEvent.KEYCODE_BACK || k == KeyEvent.KEYCODE_MENU || k == KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE) if (!first) return true
        if (k == KeyEvent.KEYCODE_GUIDE) { if (first) show(if (page == "guide") "browse" else "guide"); return true }
        val done = when {
            page == "watch" -> keyWatch(k)
            zone == "rail" -> keyRail(k, first)
            page == "browse" -> if (zone == "chips") keyChips(k) else if (listsHits) keyHits(k, first) else keyList(k, first)
            page == "guide" -> keyGuide(k, first)
            hiding -> keyHide(k)
            else -> keySettings(k)
        } || keyMenu(k)
        invalidate()
        return done || super.onKeyDown(code, e)
    }
    // Anything taken on the way down is taken on the way up too, or the system would act on it.
    override fun onKeyUp(code: Int, e: KeyEvent) = code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_ESCAPE || super.onKeyUp(code, e)

    private fun keyMenu(k: Int): Boolean {
        when (k) {
            KeyEvent.KEYCODE_BACK -> if (current != 0) show("watch") else if (zone != "rail") { zone = "rail" } else host.quit()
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
                if (later(e)) store.toggleReminder(e) else if (e.source == store.source) watch(e.channel) else { store.switchTo(e.source); wanted = e.channel }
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
            KeyEvent.KEYCODE_DPAD_CENTER -> rows.getOrNull(row)?.let { if (p != null && p.start > now()) store.toggleReminder(Entry(store.source, it, p)) else watch(it.id) }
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
    private fun keyWatch(k: Int): Boolean {
        if (options) {
            when (k) {
                KeyEvent.KEYCODE_DPAD_UP -> option = maxOf(0, option - 1); KeyEvent.KEYCODE_DPAD_DOWN -> option = minOf(3, option + 1)
                KeyEvent.KEYCODE_DPAD_LEFT -> change(-1); KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_DPAD_CENTER -> change(1)
                KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_MENU -> options = false
                else -> return false
            }
            return true
        }
        when (k) {
            KeyEvent.KEYCODE_DPAD_CENTER -> if (!tv.active) { slept = false; tv.retry() } else if (banner) { main.removeCallbacks(hide); banner = false } else flash()
            KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_CHANNEL_UP -> zap(1)
            KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_CHANNEL_DOWN -> zap(-1)
            KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_BACK -> show("browse")
            KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_MENU -> options = true
            KeyEvent.KEYCODE_MEDIA_REWIND, KeyEvent.KEYCODE_LAST_CHANNEL -> store.recent.firstOrNull { it != current }?.let { tune(it, 0) }
            KeyEvent.KEYCODE_MEDIA_FAST_FORWARD -> show("guide")
            KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> { store.toggleFavourite(current); flash() }
            else -> return false
        }
        return true
    }
    private fun label(t: List<Tv.Track>, none: String) = if (t.isEmpty()) none else t.firstOrNull { it.selected }?.name ?: "Off"
    private fun change(by: Int) {
        if (option == 3) return stepSleep(by)
        if (option == 2) { tv.picture = (tv.picture + by).mod(3); return }
        val type = if (option == 0) C.TRACK_TYPE_AUDIO else C.TRACK_TYPE_TEXT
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
        if (page != "login") drawQuestion()
        canvas.restore()
    }
    private fun drawMenu(canvas: Canvas) = with(pen) {
        // Dims the picture around the menu only: painting under it as well costs an old stick its smooth scrolling.
        val shade = 0x80000000.toInt()
        box(0f, 0f, 1280f, 32f, 0f, shade); box(0f, 688f, 1280f, 32f, 0f, shade); box(0f, 32f, 32f, 656f, 0f, shade); box(1248f, 32f, 32f, 656f, 0f, shade)
        box(20f, 20f, 1240f, 680f, 40f, Theme.container)
        PAGES.forEachIndexed { i, (id, name, icon) -> entry(44f + i * 88, name, icon, page == id && !quitting) }
        entry(44f + 88 * 3, "Quit", "power", quitting)
        box(144f, 34f, 1102f, 652f, 30f, Theme.surface)
        when (page) { "browse" -> drawBrowse(); "guide" -> drawGuide(); "settings" -> if (hiding) drawHide() else drawSettings() }
        val tvHint = if (current != 0) listOf("Back" to "Back to TV") else emptyList()
        hints(170f, 658f, if (zone == "rail" && quitting) listOf("OK" to "Quit") + tvHint else when (page) {
            "browse" -> if (listsHits) hits.getOrNull(hit).let { e -> listOf("OK" to if (!later(e)) "Watch" else if (store.reminded(e!!)) "Remove reminder" else "Remind me", "rew ff" to "Group", "menu" to "Settings") } + tvHint
                else listOf("OK" to "Watch", "pp" to "Favourite", "rew ff" to "Group", "menu" to "Settings") + tvHint
            "guide" -> listOf("OK" to rows.getOrNull(row).let { c -> val p = chosen(); if (c == null || p == null || p.start <= now()) "Watch channel" else if (store.reminded(Entry(store.source, c, p))) "Remove reminder" else "Remind me" }, "rew ff" to "2 hours", "menu" to "Now", "pp" to "Favourite") + tvHint
            else -> if (hiding) listOf("OK" to "Hide or show", "rew ff" to "Page", "pp" to "Show all", "Back" to "Done") else listOf("OK" to "Change") + tvHint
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
                category == "favourites" -> "No favourites yet. Press play/pause on a channel to add it."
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
        text(if (!found) "Zapper reminds you while it is open, half a minute before the start." else if (finding && hits.isEmpty()) "Searching…"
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
        val top = guideScroll.step(); val focus = zone == "list"; val bells = store.reminders.filter { it.source == store.source }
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
                    val bell = w > 60 && q.start > t && bells.any { it.channel == c.id && it.start == q.start }
                    if (w > 34) text((if (q.start < from) "◂ " else "") + q.title, x + 10, y + 30, 17f, if (on) Theme.ink else if (live) Theme.secondaryInk else Theme.dim, most = w - if (bell) 44 else 16)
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
    private fun drawWatch() = with(pen) {
        val c = store.find(current) ?: return@with
        val playing = tv.state == Tv.State.PLAYING
        if (!playing) {
            val failed = !tv.active && !pending
            text(if (pending) "Tuning…" else when (tv.state) {
                Tv.State.BUFFERING -> "Buffering…"; Tv.State.RECONNECTING -> "Reconnecting… (try ${tv.attempt})"
                Tv.State.FAILED -> "This channel isn't responding"; Tv.State.STOPPED -> if (slept) "The sleep timer stopped playback" else "Stopped"; else -> "Tuning…"
            }, 640f, 330f, 28f, Theme.text, true, align = 0.5f)
            block(listOf(tv.reason.ifEmpty { if (slow) "Some channels need a moment to start." else "" }, if (failed) "Press OK to ${if (tv.state == Tv.State.FAILED) "try again" else "watch again"}, or change channel." else "").filter { it.isNotEmpty() }.joinToString("\n"), 240f, 360f, 800f, 20f, Theme.dim, centre = true)
        }
        slide.goal = if (banner || !playing) 1f else 0f
        val s = slide.step()
        if (s > 0.01f) {
            val y = 720 - 208 * s; val p = airing(c); val next = coming(c, 1).firstOrNull()
            box(20f, y, 1240f, 188f, 40f, Theme.FLOAT); box(44f, y + 24, 124f, 96f, 22f, Theme.surface); logo(logos[c.logo], c.number, 54f, y + 32, 104f, 80f)
            text("${c.number}  ${c.name}" + if (c.id in store.favourites) "  ★" else "", 190f, y + 32, 19f, Theme.primary, true, 730f)
            text(p?.title ?: if (next != null) "Between programmes" else "No guide information", 190f, y + 64, 28f, Theme.text, true, 730f)
            if (p != null) { bar(190f, y + 90, 730f, part(p)); text(span(p) + if (p.episodeLine.isEmpty()) "" else "   ·   ${p.episodeLine}", 190f, y + 112, 17f, Theme.dim, most = 730f) }
            text(clock(now()), 964f, y + 34, 24f, Theme.text)
            if (next != null) { text("Next at ${clock(next.start)}", 964f, y + 66, 16f, Theme.primary); text(next.title, 964f, y + 92, 18f, Theme.text, most = 260f) }
            hints(48f, y + 158, listOf("▲▼" to "Channel", "◀" to "List", "ff" to "Guide", "rew" to "Last channel", "pp" to "Favourite", "menu" to "Options"))
        }
        if (options) {
            box(748f, 174f, 500f, 324f, 32f, Theme.FLOAT); text("Options", 772f, 206f, 22f, Theme.text, true)
            val values = listOf("Audio" to label(tv.tracks(C.TRACK_TYPE_AUDIO), "None"), "Subtitles" to label(tv.tracks(C.TRACK_TYPE_TEXT), "None on this channel"), "Picture" to listOf("Fit", "Zoom", "Stretch")[tv.picture], "Sleep Timer" to sleepText())
            values.forEachIndexed { i, (name, value) ->
                val y = 232f + i * 56; val on = i == option
                if (on) box(762f, y, 472f, 52f, 26f, Theme.primary)
                text(name, 780f, y + 26, 19f, if (on) Theme.ink else Theme.text, true); text("‹ $value ›", 1218f, y + 26, 17f, if (on) Theme.ink else Theme.dim, most = 280f, align = 1f)
            }
            text(tv.info, 772f, 476f, 14f, Theme.dim, most = 452f)
        }
    }

    private companion object {
        const val ROW = 92f; const val LIST_Y = 142f; const val LIST_H = 488f
        const val GROW = 66f; const val GUIDE_Y = 202f; const val GUIDE_H = 428f; const val NAME = 220f; const val SPAN = 7200L
        const val HIDE_Y = 136f; const val HIDE_H = 494f
        val VOLUME = setOf(KeyEvent.KEYCODE_VOLUME_UP, KeyEvent.KEYCODE_VOLUME_DOWN, KeyEvent.KEYCODE_VOLUME_MUTE)
        val PAGES = listOf(Triple("browse", "Channels", "live_tv"), Triple("guide", "Guide", "calendar_view_day"), Triple("settings", "Settings", "settings"))
    }
}
