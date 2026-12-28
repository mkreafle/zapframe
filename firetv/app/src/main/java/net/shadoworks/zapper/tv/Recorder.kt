package net.shadoworks.zapper.tv

import android.os.Handler
import android.os.Looper
import org.json.JSONArray
import org.json.JSONObject
import java.io.IOException
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.NetworkInterface
import java.net.URI
import java.net.URL
import java.util.concurrent.Executors

/** A programme that is, was or will be recorded. */
class Recording(o: JSONObject) {
    enum class State { PLANNED, RUNNING, FINISHING, WAITING, DONE, FAILED }
    val id: String = o.optString("id"); val source: String = o.optString("source"); val channel = o.optInt("channel")
    val number: String = o.optString("number"); val name: String = o.optString("name"); val image: String = o.optString("image")
    val programme = Programme(o.optLong("start"), o.optLong("stop"), o.optString("title"), o.optString("subtitle"), o.optString("desc"), o.optString("episode"))
    val state = State.entries.getOrElse(o.optInt("state")) { State.FAILED }
    val problem: String = o.optString("problem"); val series: String = o.optString("series")
    val size = o.optLong("size"); val seconds = maxOf(0, o.optLong("ended") - o.optLong("began")).let { if (o.optLong("began") > 0 && o.optLong("ended") > 0) it else 0 }
    val position = o.optInt("position"); val kind: String = o.optString("kind").ifEmpty { "ts" }
    /** Commercials, from and to in seconds. */
    val breaks: List<Pair<Float, Float>> = o.optJSONArray("breaks").let { a -> if (a == null) emptyList() else (0 until a.length() / 2).map { a.optDouble(it * 2).toFloat() to a.optDouble(it * 2 + 1).toFloat() } }
    val open get() = state == State.PLANNED || state == State.RUNNING
    val playable get() = state != State.PLANNED && state != State.FAILED && size > 0
}
class Series(o: JSONObject) {
    val id: String = o.optString("id"); val title: String = o.optString("title"); val source: String = o.optString("source"); val channel = o.optInt("channel"); val onlyNew = o.optBoolean("onlyNew")
}

object Recordings {
    const val PORT = 47853
    class Device(val id: String, val name: String, val you: Boolean)
    class State(o: JSONObject = JSONObject()) {
        private fun <T> all(a: JSONArray?, make: (JSONObject) -> T) = if (a == null) emptyList() else (0 until a.length()).mapNotNull { a.optJSONObject(it) }.map(make)
        val id: String = o.optString("id"); val away = address(o.optString("away")) // over Tailscale
        val name: String = o.optString("name"); val code: String = o.optString("code"); val free = o.optLong("free", -1)
        val margin = o.optInt("margin"); val marks = o.optBoolean("markCommercials", true); val convert = o.optBoolean("convert")
        val list = all(o.optJSONArray("recordings"), ::Recording); val series = all(o.optJSONArray("series"), ::Series)
        val devices = all(o.optJSONArray("devices")) { Device(it.optString("id"), it.optString("name").ifEmpty { "Unnamed device" }, it.optBoolean("you")) }
    }

    /** What was typed as http://host:port, or empty. */
    fun address(typed: String): String {
        val s = typed.trim(); val named = "://" in s
        val u = runCatching { URI(if (named) s else "http://$s") }.getOrNull() ?: return ""
        if (u.host.isNullOrEmpty() || u.scheme.lowercase() !in listOf("http", "https")) return ""
        return u.scheme.lowercase() + "://" + u.host + if (u.port > 0) ":${u.port}" else if (u.scheme.equals("http", true)) ":$PORT" else ""
    }
    fun host(address: String) = address.substringAfter("://").removeSuffix(":$PORT")

    /** Seconds before and after a programme that are recorded as well. */
    private fun margins(margin: Int) = listOf(0L to 0L, 60L to 180L, 120L to 300L, 300L to 900L)[margin.coerceIn(0, 3)]
    /** Why a programme can't be recorded along with the rest, or empty. */
    fun conflict(list: List<Recording>, source: String, channel: Int, from: Long, to: Long, tuners: Int, margin: Int): String {
        if (source != "hdhr" || tuners <= 0) return ""
        val (before, after) = margins(margin); val start = from - before; val stop = to + after
        val near = list.filter { it.open && it.source == source && it.programme.start - before < stop && it.programme.stop + after > start }
        if (near.any { it.channel == channel && it.programme.start <= from && it.programme.stop >= to }) return "" // the same channel needs no other tuner
        // The most at any one time: that is always when one of them begins.
        val busy = near.maxOfOrNull { a -> val t = maxOf(start, a.programme.start - before); near.filter { it.programme.start - before <= t && it.programme.stop + after > t }.map { it.channel }.toSet().size } ?: 0
        return if (busy < tuners) "" else if (tuners == 1) "The tuner is already recording something else then." else "All $tuners tuners are already recording then."
    }
}

/** Zapframe Recorder on a server: this device plans and plays, the server records. Used from the main thread. */
class Recorder(private val store: Store) {
    private val main = Handler(Looper.getMainLooper())
    private val pool = Executors.newFixedThreadPool(2)
    var changed: () -> Unit = {}
    var state = Recordings.State(); private set
    var reached = false; private set
    var refused = false; private set
    var found = ""; private set // an address on this network
    val address get() = store.setting("recorder"); val token get() = store.setting("recorderToken")
    val active get() = token.isNotEmpty()
    private var session = 0; private var close = false
    private class Problem(message: String, val code: Int = 0) : Exception(message)

    val info: String get() {
        val name = state.name.ifEmpty { "The recorder" }
        return when {
            refused -> "$name doesn't know this device any more. Disconnect, then add it again."
            !reached -> "$name can't be reached at ${Recordings.host(address)}"
            state.free < 0 -> name
            else -> "$name, ${state.free / 1000000000} GB free"
        }
    }
    fun find(id: String) = state.list.firstOrNull { it.id == id }
    fun on(source: String, channel: Int) = state.list.firstOrNull { it.source == source && it.channel == channel && it.state == Recording.State.RUNNING }
    fun at(source: String, channel: Int, start: Long) = state.list.firstOrNull { it.source == source && it.channel == channel && it.programme.start == start && it.open }
    fun series(source: String, channel: Int, title: String) = state.series.firstOrNull { it.source == source && it.channel == channel && it.title.equals(title, true) }
    fun video(r: Recording) = "$address/recordings/${r.id}/video.${r.kind}"

    private val poll = object : Runnable { override fun run() { main.removeCallbacks(this); if (active) { refresh(); main.postDelayed(this, if (close) 5000 else 60000) } } }
    fun start() = poll.run()
    fun stop() = main.removeCallbacks(poll)
    /** Whether somebody is looking at its list. */
    fun watch(on: Boolean) { if (close != on) { close = on; poll.run() } }

    private fun send(base: String, key: String, path: String, body: JSONObject?): JSONObject {
        val c = URL(base + path).openConnection() as HttpURLConnection
        try {
            c.connectTimeout = 8000; c.readTimeout = 15000; c.instanceFollowRedirects = false // the token is for this one only
            if (key.isNotEmpty()) c.setRequestProperty("Authorization", "Bearer $key")
            if (body != null) { c.requestMethod = "POST"; c.doOutput = true; c.setRequestProperty("Content-Type", "application/json"); c.outputStream.use { it.write(body.toString().toByteArray()) } }
            val code = c.responseCode
            val o = runCatching { JSONObject((if (code < 400) c.inputStream else c.errorStream).use { it.reader().readText() }) }.getOrNull()
            if (code !in 200..299) throw Problem(o?.optString("error").orEmpty().ifEmpty { "The recorder can't be reached." }, code)
            return o ?: throw Problem("There is no Zapframe Recorder at that address.")
        } catch (e: IOException) { throw Problem("The recorder can't be reached.") } finally { c.disconnect() }
    }
    private fun run(base: String, key: String, path: String, body: JSONObject?, done: (JSONObject?, Problem?) -> Unit) {
        val mine = session
        pool.execute {
            val r = runCatching { send(base, key, path, body) }
            main.post { if (mine == session) done(r.getOrNull(), r.exceptionOrNull()?.let { it as? Problem ?: Problem("The recorder can't be reached.") }) }
        }
    }
    private fun take(o: JSONObject) {
        if (!o.has("recordings")) return
        state = Recordings.State(o); reached = true; refused = false
        if (state.id != store.setting("recorderId")) store.remember("recorderId" to state.id)
        if (state.away.isNotEmpty() && state.away != address && state.away != other) store.remember("recorderOther" to state.away)
    }
    /** Where it can be reached from elsewhere, or at home if [address] is that. */
    private val other get() = store.setting("recorderOther")
    fun refresh() = look(false)
    private fun look(second: Boolean) {
        if (!active) return
        val asked = address
        run(asked, token, "/state", null) { o, e ->
            if (asked != address) return@run
            if (o != null) take(o) else { reached = false; refused = e?.code == 401; if (!refused && !second) tryOther() }
            changed()
        }
    }
    /** Leaving home or coming back. The token only goes there once it has said that it is the same recorder. */
    private fun tryOther() {
        val there = other; val id = store.setting("recorderId")
        if (there.isEmpty() || id.isEmpty()) return
        run(there, "", "/zapframe", null) { o, _ -> if (o?.optString("id") == id && there == other) { store.remember("recorder" to there, "recorderOther" to address); look(true) } }
    }
    /** [done] gets a problem in words, or nothing. */
    fun post(path: String, body: JSONObject, done: (String) -> Unit = {}) = run(address, token, path, body) { o, e -> if (o != null) take(o); done(e?.message ?: ""); changed() }

    fun pair(typed: String, code: String, done: (String) -> Unit) {
        val base = Recordings.address(typed)
        if (base.isEmpty()) return done("That isn't an address. It looks like 192.168.1.10 or a name.")
        run(base, "", "/pair", JSONObject().put("code", code.trim()).put("device", store.deviceName)) { o, e ->
            val key = o?.optString("token") ?: ""
            if (key.isEmpty()) return@run done(e?.message ?: "There is no Zapframe Recorder at that address.")
            session++; store.remember("recorder" to base, "recorderToken" to key, "recorderOther" to null, "recorderId" to null); state = Recordings.State(); start(); done("")
        }
    }
    fun leave() {
        val base = address; val key = token
        pool.execute { runCatching { send(base, key, "/unpair", JSONObject()) } } // if it can't be reached it keeps a token that nobody has
        session++; stop(); store.remember("recorder" to null, "recorderToken" to null, "recorderOther" to null, "recorderId" to null); state = Recordings.State(); reached = false; refused = false; changed()
    }
    fun record(source: String, c: Channel, p: Programme?, every: Boolean, onlyNew: Boolean, done: (String) -> Unit) {
        val now = System.currentTimeMillis() / 1000
        val q = p ?: Programme(now, now + 7200, c.name, "", "", "")
        post("/record", JSONObject().put("source", source).put("channel", c.id).put("number", c.number).put("name", c.name).put("start", q.start).put("stop", q.stop)
            .put("title", q.title).put("subtitle", q.subtitle).put("desc", q.desc).put("episode", q.episode).put("every", every).put("onlyNew", onlyNew), done)
    }
    fun search() = pool.execute {
        runCatching {
            DatagramSocket().use { s ->
                s.broadcast = true; s.soTimeout = 1500
                val q = "zapframe-recorder?".toByteArray()
                val targets = NetworkInterface.getNetworkInterfaces().toList().filter { it.isUp && !it.isLoopback }.flatMap { n -> n.interfaceAddresses.mapNotNull { it.broadcast } } + InetAddress.getByName("255.255.255.255")
                repeat(2) { for (t in targets) runCatching { s.send(DatagramPacket(q, q.size, t, Recordings.PORT)) } }
                val p = DatagramPacket(ByteArray(2048), 2048)
                while (true) {
                    s.receive(p)
                    val o = runCatching { JSONObject(String(p.data, 0, p.length)) }.getOrNull() ?: continue
                    val port = o.optInt("port")
                    if (o.optInt("zapframeRecorder") == 1 && port in 1..65535) { val at = "http://${p.address.hostAddress}:$port"; main.post { found = at; changed() }; break }
                }
            }
        }
    }
}
