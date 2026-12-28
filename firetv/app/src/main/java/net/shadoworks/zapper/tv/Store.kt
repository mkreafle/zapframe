package net.shadoworks.zapper.tv

import android.content.Context
import android.os.Handler
import android.os.Looper
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.NetworkInterface
import java.net.URL
import java.net.UnknownHostException
import java.util.concurrent.Executors
import javax.net.ssl.SSLException

/** Channels, guide, favourites and logins. Everything here is used from the main thread; loading runs beside it. */
class Store(context: Context) {
    class Problem(message: String) : Exception(message)
    class Source(val id: String, val name: String)

    private val prefs = context.getSharedPreferences("zapper", Context.MODE_PRIVATE)
    private val cache = context.cacheDir
    private val main = Handler(Looper.getMainLooper())
    private val pool = Executors.newCachedThreadPool()
    private var session = 0
    var changed: () -> Unit = {}
    var sourceChanged: () -> Unit = {}
    var ready: () -> Unit = {}

    var source = ""; private set
    var channels = listOf<Channel>(); private set
    var categories = listOf<Category>(); private set
    var listing = Listing(); private set
    var favourites = setOf<Int>(); private set
    var recent = listOf<Int>(); private set
    var hidden = setOf<Int>(); private set
    /** The channels that aren't hidden. */
    var shown = listOf<Channel>(); private set
    var reminders = listOf<Entry>(); private set
    var busy = false; private set
    var error = ""; private set
    var guideStatus = ""; private set
    private var byId = mapOf<Int, Channel>()
    private var guideAt = 0L
    private var askedAt = 0L

    private fun s(key: String) = prefs.getString(key, "") ?: ""
    private fun put(vararg pairs: Pair<String, Any?>) = prefs.edit().apply {
        for ((k, v) in pairs) when (v) { null -> remove(k); is Boolean -> putBoolean(k, v); else -> putString(k, v.toString()) }
    }.apply()
    val server get() = s("server"); val user get() = s("user"); val pass get() = s("pass"); val epgUrl get() = s("epg")
    val playlist get() = s("playlist"); val playlistEpg get() = s("playlistEpg")
    val tuner get() = s("tuner"); val tuners get() = s("tuners").toIntOrNull() ?: 0
    var resumeLast get() = prefs.getBoolean("resume", false); set(v) = put("resume" to v)
    var matchFilm get() = prefs.getBoolean("film", false); set(v) = put("film" to v)
    var rewind get() = s("rewind").toIntOrNull() ?: 1; set(v) = put("rewind" to v)
    /** For the recorder, which keeps its address and key here. */
    fun setting(key: String) = s(key)
    fun remember(vararg pairs: Pair<String, Any?>) = put(*pairs)
    val deviceName: String = android.provider.Settings.Global.getString(context.contentResolver, "device_name")?.ifEmpty { null } ?: android.os.Build.MODEL
    /** What a recorder needs to record the same channels. */
    fun sourcesForRecorder() = org.json.JSONObject().apply {
        if (server.isNotEmpty()) put("iptv", org.json.JSONObject().put("server", server).put("user", user).put("password", pass).put("epgUrl", epgUrl))
        if (playlist.isNotEmpty()) put("m3u", org.json.JSONObject().put("url", playlist).put("epgUrl", playlistEpg))
        if (tuner.isNotEmpty()) put("hdhr", org.json.JSONObject().put("address", tuner))
    }
    var format get() = s("format").ifEmpty { "ts" }; set(v) = put("format" to v)
    val tunerInfo get() = "HDHomeRun at ${tuner.substringAfter("://")}" + if (tuners > 0) ", $tuners tuner${if (tuners == 1) "" else "s"}" else ""

    private fun has(id: String) = when (id) { "iptv" -> server.isNotEmpty(); "m3u" -> playlist.isNotEmpty(); "hdhr" -> tuner.isNotEmpty(); else -> false }
    val sources get() = listOf(Source("iptv", "IPTV"), Source("m3u", "Playlist"), Source("hdhr", "HDHomeRun")).filter { has(it.id) }

    fun find(id: Int) = byId[id]
    fun programmes(c: Channel) = listing.guide[c.epgId] ?: emptyList()

    fun start() {
        reminders = Reminders.load(s("reminders"))
        val last = s("source")
        enter(if (has(last)) last else sources.firstOrNull()?.id ?: "")
        reload(); findTuner()
    }
    private fun enter(id: String) {
        source = id
        favourites = ids("favourites").toSet(); recent = ids("recent"); hidden = ids("hidden").toSet(); sift()
    }
    private fun ids(name: String) = s("$source.$name").split(',').mapNotNull { it.toIntOrNull() }
    fun toggleFavourite(id: Int) {
        favourites = if (id in favourites) favourites - id else favourites + id
        put("$source.favourites" to favourites.joinToString(",")); changed()
    }
    private fun sift() { shown = if (hidden.isEmpty()) channels else channels.filter { it.id !in hidden } }
    private fun hide(ids: Set<Int>) { hidden = ids; put("$source.hidden" to ids.joinToString(",").ifEmpty { null }); sift(); changed() }
    fun toggleHidden(id: Int) = hide(if (id in hidden) hidden - id else hidden + id)
    fun showAll() = hide(emptySet())

    fun reminded(e: Entry) = reminders.any { it.same(e) }
    fun toggleReminder(e: Entry) { keep(if (reminded(e)) reminders.filter { !it.same(e) } else (reminders + e).sortedBy { it.start }); changed() }
    private fun keep(list: List<Entry>) { reminders = list; put("reminders" to if (list.isEmpty()) null else Reminders.save(list)) }
    private fun forgetReminders(id: String) = keep(reminders.filter { it.source != id })
    fun takeDue(): List<Entry> {
        if (reminders.isEmpty() || reminders[0].start - Reminders.LEAD > now()) return emptyList()
        val (due, later) = Reminders.due(reminders, now())
        keep(later); changed(); return due
    }
    /** Looks through the guide beside the main thread; an old stick needs a moment for it. */
    fun search(text: String, done: (List<Entry>) -> Unit) {
        val from = source; val list = shown; val guide = listing.guide
        load({ search(from, list, guide, text, now()) }, done = done)
    }
    fun watched(id: Int) { recent = (listOf(id) + (recent - id)).take(20); put("$source.recent" to recent.joinToString(",")) }

    fun switchTo(id: String) {
        if (id == source || !has(id)) return
        clear(); enter(id); put("source" to id); sourceChanged(); reload()
    }
    private fun clear() {
        session++; channels = emptyList(); byId = emptyMap(); shown = emptyList(); categories = emptyList(); listing = Listing()
        guideStatus = ""; guideAt = 0; error = ""; busy = false
    }
    private fun leave(id: String, vararg keys: String) {
        put(*(keys.toList() + "$id.favourites" + "$id.recent" + "$id.hidden").map { it to null }.toTypedArray())
        forgetReminders(id)
        cacheFile(id).delete()
        if (source == id) { clear(); enter(sources.firstOrNull()?.id ?: ""); put("source" to source); sourceChanged(); reload() } else changed()
    }
    fun signOut() = leave("iptv", "server", "user", "pass", "epg")
    fun removePlaylist() = leave("m3u", "playlist", "playlistEpg")

    // ---- network

    private fun connect(address: String, tries: Int = 5): HttpURLConnection {
        val c = URL(address).openConnection() as HttpURLConnection
        c.connectTimeout = 10000; c.readTimeout = 45000; c.instanceFollowRedirects = false
        c.setRequestProperty("User-Agent", "Zapframe TV/${BuildInfo.VERSION}")
        val code = c.responseCode
        if (code in 300..399 && tries > 0) { // also from http to https, which Android doesn't follow by itself
            val next = c.getHeaderField("Location")?.let { URL(URL(address), it) }; c.disconnect()
            if (next != null && next.protocol in listOf("http", "https")) return connect(next.toString(), tries - 1)
        }
        if (code == 401 || code == 403) throw Problem("The server rejected that username or password.")
        if (code !in 200..299) throw Problem("The server answered with an error (HTTP $code).")
        return c
    }
    private fun <T> open(address: String, read: (InputStream) -> T): T = connect(address).run { try { inputStream.use(read) } finally { disconnect() } }
    private fun text(address: String) = open(address) { Epg.plain(it).reader().readText() }
    // Exceptions can contain the address, and with it the password, so only these words are shown.
    private fun explain(e: Throwable) = when (e) {
        is Problem -> e.message!!
        is UnknownHostException -> "Couldn't find that server. Check the address and your network."
        is SSLException -> "Couldn't make a secure connection. If the server has no HTTPS, start the address with http://"
        is OutOfMemoryError -> "That list is too big for this device."
        is IOException -> "Couldn't reach the server. Check the address and your network."
        else -> "The server sent something Zapframe doesn't understand."
    }
    /** Runs [work] beside the main thread; its result is dropped if the source has changed meanwhile. */
    private fun <T> load(work: () -> T, failed: (Throwable) -> Unit = {}, always: Boolean = false, done: (T) -> Unit) {
        val mine = session
        pool.execute {
            val r = runCatching(work)
            main.post { if (always || mine == session) r.fold(done, failed) }
        }
    }

    // ---- signing in

    private fun fail(why: String) { busy = false; error = why; changed() }
    fun clearError() { error = "" }

    fun login(serverText: String, userText: String, password: String, epg: String, done: () -> Unit) {
        val a = Xtream.server(serverText); val u = userText.trim()
        if (a.isEmpty()) return fail("Enter a server address, such as https://example.com")
        if (u.isEmpty()) return fail("Enter your username.")
        busy = true; error = ""; changed()
        load({ Xtream.problem(text(Xtream.api(a, u, password))).let { if (it.isNotEmpty()) throw Problem(it) } }, { fail(explain(it)) }) {
            if (a != server) { put("iptv.favourites" to null, "iptv.recent" to null, "iptv.hidden" to null); forgetReminders("iptv") } // ids belong to a server
            put("server" to a, "user" to u, "pass" to password, "epg" to epg.trim())
            adopt("iptv"); done()
        }
    }
    fun openPlaylist(address: String, epg: String, done: () -> Unit) {
        val tries = M3u.candidates(address)
        if (tries.isEmpty()) return fail("Enter the playlist's address, such as https://example.com/list.m3u")
        if (epg.isNotBlank() && M3u.candidates(epg).isEmpty()) return fail("That guide address doesn't look right.")
        busy = true; error = ""; changed()
        load({
            var last: Throwable? = null
            for (t in tries) try { readPlaylist(t); return@load t } catch (e: Problem) { throw e } catch (e: IOException) { last = e }
            throw last!!
        }, { fail(explain(it)) }) { url ->
            if (url != playlist) { put("m3u.favourites" to null, "m3u.recent" to null, "m3u.hidden" to null); forgetReminders("m3u") }
            put("playlist" to url, "playlistEpg" to epg.trim()); adopt("m3u"); done()
        }
    }
    private fun adopt(id: String) { cacheFile(id).delete(); clear(); enter(id); put("source" to id); sourceChanged(); reload() }
    private fun readPlaylist(url: String): M3u.Playlist {
        val p = open(url) { M3u.parse(Epg.plain(it).bufferedReader(), url) }
        if (!p.valid) throw Problem("There is no M3U playlist at that address.")
        if (p.channels.isEmpty()) throw Problem("That playlist has no live channels.")
        return p
    }

    fun addTuner(address: String) {
        val base = Hdhr.address(address)
        if (base.isEmpty()) return fail("Enter the HDHomeRun's address, such as 192.168.1.20")
        probe(base, true)
    }
    private fun probe(base: String, use: Boolean) = load({ Hdhr.device(text("$base/discover.json"), base) ?: throw Problem("There is no HDHomeRun at that address.") },
        { if (use) fail(if (it is Problem) it.message!! else "Couldn't reach an HDHomeRun at that address.") }, always = true) { d ->
        // With several on the network, stay with the one already in use.
        val known = s("tunerId")
        if (!use && known.isNotEmpty() && known != d.id) return@load
        val moved = d.base != tuner
        put("tuner" to d.base, "tunerId" to d.id, "tuners" to d.tuners)
        if (use || source.isEmpty()) { if (source != "hdhr") switchTo("hdhr") else reload() }
        else if (moved && source == "hdhr") reload() else changed()
    }
    fun findTuner() = pool.execute {
        runCatching {
            DatagramSocket().use { socket ->
                socket.broadcast = true; socket.soTimeout = 700
                val q = Hdhr.request(); val found = HashSet<String>()
                repeat(3) { // broadcasts get lost, Wi-Fi above all
                    val targets = NetworkInterface.getNetworkInterfaces().toList().filter { it.isUp && !it.isLoopback }
                        .flatMap { n -> n.interfaceAddresses.mapNotNull { it.broadcast } } + InetAddress.getByName("255.255.255.255")
                    for (t in targets) runCatching { socket.send(DatagramPacket(q, q.size, t, Hdhr.PORT)) }
                    runCatching {
                        while (true) {
                            val p = DatagramPacket(ByteArray(1500), 1500); socket.receive(p)
                            val base = Hdhr.reply(p.data, p.length)
                            if (base.isNotEmpty() && found.add(base)) main.post { probe(base, false) }
                        }
                    }
                }
            }
        }
    }

    // ---- channels and guide

    private class Loaded(val channels: List<Channel>, val categories: List<Category>, val guide: String = "")
    fun reload() {
        if (!has(source)) { changed(); return }
        session++; busy = true; error = ""; askedAt = System.currentTimeMillis(); changed()
        val from = source
        if (guideAt == 0L) load({ readGuide(cacheFile(from), from) }) { if (guideAt == 0L) use(it) }
        load({ loadChannels(from) }, {
            if (from == "hdhr") { fail("Couldn't reach the HDHomeRun. Check that it is on and on this network."); findTuner() } // it may have a new address
            else fail(explain(it))
        }) { r ->
            busy = false
            if (r.channels.isEmpty()) return@load fail(if (from == "hdhr") "The HDHomeRun has no channels. Run a channel scan on its own web page first." else "The server didn't return any live channels.")
            channels = r.channels; categories = r.categories; byId = channels.associateBy { it.id }; sift()
            match(); loadGuide(from, r.guide); ready(); changed()
        }
    }
    private fun loadChannels(from: String): Loaded = when (from) {
        "hdhr" -> {
            val list = Hdhr.channels(text("$tuner/lineup.json"))
            Loaded(list, listOf(Category("hd", "HD"), Category("box", "HDHomeRun Favourites")).filter { c -> list.any { c.id in it.categories } })
        }
        "m3u" -> readPlaylist(playlist).let { Loaded(it.channels, it.categories, it.guide) }
        else -> {
            val groups = runCatching { Xtream.categories(text(Xtream.api(server, user, pass, "get_live_categories"))) }.getOrDefault(emptyList())
            Loaded(Xtream.channels(text(Xtream.api(server, user, pass, "get_live_streams"))), groups)
        }
    }
    private fun cacheFile(id: String) = File(cache, "guide-$id.xml")
    private fun now() = System.currentTimeMillis() / 1000
    private fun readGuide(file: File, from: String) = file.inputStream().use { Epg.parse(it, from == "hdhr", now() - 3600, now() + 3 * 86400) }

    private fun loadGuide(from: String, named: String) {
        if (guideAt == 0L) guideStatus = "Loading guide…"
        val own = if (from == "m3u") M3u.candidates(playlistEpg.ifEmpty { named }).firstOrNull() else null
        if (from == "m3u" && own == null) { guideStatus = "This playlist has no guide"; return }
        load({
            fun fetch(url: String): Listing {
                val part = File.createTempFile("guide", ".part", cache)
                try {
                    open(url) { i -> part.outputStream().use { i.copyTo(it, 1 shl 16) } }
                    return readGuide(part, from).also { if (it.guide.isNotEmpty()) part.renameTo(cacheFile(from)) }
                } finally { part.delete() }
            }
            if (from == "hdhr") {
                // The key for the guide service changes, so ask the tuner for it every time.
                val auth = Hdhr.device(text("$tuner/discover.json"), tuner)!!.auth
                try { fetch(Hdhr.guideUrl(auth, true)) } catch (e: Exception) { Hdhr.shortGuide(text(Hdhr.guideUrl(auth, false))) } // not every tuner may have the long one
            } else fetch(own ?: if (epgUrl.isNotEmpty()) epgUrl else Xtream.guide(server, user, pass))
        }, {
            guideStatus = if (guideAt > 0) "Couldn't update the guide; showing the last copy" else "The guide couldn't be loaded"; changed()
        }) { if (it.guide.isEmpty()) { guideStatus = "The guide has no programmes"; changed() } else { use(it); guideAt = now() } }
    }
    private fun use(l: Listing) {
        if (l.guide.isEmpty()) return
        android.util.Log.i("Zapframe", "guide: ${l.guide.size} channels, ${l.guide.values.sumOf { it.size }} programmes, ${(System.currentTimeMillis() - askedAt) / 1000f} s after loading began")
        listing = l; guideAt = maxOf(guideAt, 1); guideStatus = "Guide covers ${l.guide.size} channels"; match(); changed()
    }
    private fun match() {
        for (c in channels) {
            if (listing.names.isNotEmpty() && c.epgId !in listing.guide)
                sequenceOf(c.epgName, c.name, c.epgId).firstNotNullOfOrNull { listing.names[Epg.nameKey(it)] }?.let { c.epgId = it }
            if (c.logo.isEmpty()) c.logo = listing.logos[c.epgId] ?: ""
        }
    }
    /** Called now and then: a guide older than three hours is fetched again. */
    fun refreshOldGuide() { if (guideAt > 1 && now() - guideAt > 3 * 3600 && !busy) { guideAt = now(); reload() } }

    fun streamUrl(c: Channel, other: Boolean): String {
        if (c.url.isNotEmpty()) return c.url
        return Xtream.stream(server, user, pass, c.id, if ((format == "ts") != other) "ts" else "m3u8")
    }
    /** For test builds, so that a login needn't be typed with a remote. */
    fun provision(values: Map<String, String>) = put(*values.toList().toTypedArray())
}
object BuildInfo { const val VERSION = "1.7.0" }
