package net.shadoworks.zapper.tv

import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedReader
import java.net.URI
import java.net.URLDecoder
import java.net.URLEncoder
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest
import java.util.zip.CRC32

fun encode(s: String): String = URLEncoder.encode(s, "UTF-8").replace("+", "%20")
private fun JSONArray.objects() = (0 until length()).mapNotNull { optJSONObject(it) }
private fun JSONObject.text(key: String) = if (isNull(key)) "" else optString(key)
private fun uri(s: String) = runCatching { URI(s) }.getOrNull()?.takeIf { !it.host.isNullOrEmpty() }

/** Xtream Codes servers. */
object Xtream {
    fun server(input: String): String {
        var s = input.trim()
        if (s.isEmpty()) return ""
        if ("://" !in s) s = "https://$s"
        val u = uri(s) ?: return ""
        if (u.scheme.lowercase() !in listOf("http", "https")) return ""
        // People often paste the whole playlist link; keep only the server part.
        var path = u.rawPath ?: ""
        for (file in listOf("player_api.php", "get.php", "xmltv.php")) path = path.removeSuffix(file)
        return u.scheme.lowercase() + "://" + u.host + (if (u.port > 0) ":${u.port}" else "") + path.trimEnd('/')
    }
    private fun login(user: String, password: String) = "username=${encode(user)}&password=${encode(password)}"
    fun api(server: String, user: String, password: String, action: String = "") =
        "$server/player_api.php?${login(user, password)}" + if (action.isEmpty()) "" else "&action=$action"
    fun guide(server: String, user: String, password: String) = "$server/xmltv.php?${login(user, password)}"
    fun stream(server: String, user: String, password: String, id: Int, format: String) =
        "$server/live/${encode(user)}/${encode(password)}/$id.$format"

    /** Empty when the login is fine. */
    fun problem(json: String): String {
        val info = runCatching { JSONObject(json).optJSONObject("user_info") }.getOrNull()
        val status = info?.text("status") ?: ""
        return when {
            info == null || info.length() == 0 -> "That server didn't answer like an Xtream Codes server. Check the address."
            info.text("auth") != "1" -> "The server rejected that username or password."
            status.isNotEmpty() && !status.equals("Active", true) -> "This account is not active (status: $status)."
            else -> ""
        }
    }
    fun channels(json: String): List<Channel> = JSONArray(json).objects().mapNotNull { o ->
        val id = o.text("stream_id").toIntOrNull() ?: 0
        if (id <= 0) return@mapNotNull null
        val num = o.text("num").toDoubleOrNull()?.toInt() ?: 0
        val groups = LinkedHashSet<String>()
        o.optJSONArray("category_ids")?.let { for (i in 0 until it.length()) groups += it.optString(i) }
        o.text("category_id").let { if (it.isNotEmpty()) groups += it }
        Channel(id, num, num.toString(), o.text("name").trim(), o.text("stream_icon"), o.text("epg_channel_id"), categories = groups.toList())
    }.sortedBy { it.num }
    fun categories(json: String) = JSONArray(json).objects().map { Category(it.text("category_id"), it.text("category_name")) }
}

/** HDHomeRun tuners. */
object Hdhr {
    const val PORT = 65001
    class Device(val base: String, val id: String, val name: String, val auth: String, val tuners: Int)

    private fun checksum(b: ByteArray, n: Int) = CRC32().apply { update(b, 0, n) }.value.toInt()
    fun request(): ByteArray { // any tuner (type 1), any id
        val load = byteArrayOf(1, 4, 0, 0, 0, 1, 2, 4, -1, -1, -1, -1)
        val b = ByteBuffer.allocate(8 + load.size).putShort(2).putShort(load.size.toShort()).put(load)
        return b.order(ByteOrder.LITTLE_ENDIAN).putInt(checksum(b.array(), 4 + load.size)).array()
    }
    /** The tuner's address, or empty if this isn't a valid reply. */
    fun reply(d: ByteArray, size: Int = d.size): String {
        if (size < 8) return ""
        val b = ByteBuffer.wrap(d, 0, size)
        if (b.getShort(0).toInt() != 3) return ""
        val end = 4 + (b.getShort(2).toInt() and 0xffff)
        if (size != end + 4 || b.order(ByteOrder.LITTLE_ENDIAN).getInt(end) != checksum(d, end)) return ""
        var i = 4
        while (i + 2 <= end) {
            val tag = d[i++].toInt() and 0xff
            var n = d[i++].toInt() and 0xff
            if (n and 0x80 != 0) { if (i >= end) return ""; n = (n and 0x7f) or ((d[i++].toInt() and 0xff) shl 7) }
            if (i + n > end) return ""
            if (tag == 0x2a) return address(String(d, i, n, Charsets.ISO_8859_1))
            i += n
        }
        return ""
    }
    fun address(input: String): String {
        val s = input.trim()
        val u = uri(if ("://" in s) s else "http://$s") ?: return ""
        return if (u.scheme != "http") "" else "http://${u.host}" + if (u.port > 0 && u.port != 80) ":${u.port}" else ""
    }
    fun device(json: String, base: String): Device? {
        val o = runCatching { JSONObject(json) }.getOrNull() ?: return null
        if (o.text("DeviceID").isEmpty() || !o.has("LineupURL")) return null
        return Device(base, o.text("DeviceID"), o.text("FriendlyName").ifEmpty { "HDHomeRun" }, o.text("DeviceAuth"), o.optInt("TunerCount"))
    }
    fun channelId(number: String): Int {
        val p = number.split('.')
        val major = p[0].toIntOrNull() ?: return 0
        val minor = if (p.size > 1) p[1].toIntOrNull() ?: return 0 else 0
        return if (p.size > 2 || major !in 0..99999 || minor !in 0..9999) 0 else major * 10000 + minor
    }
    fun channels(json: String): List<Channel> = JSONArray(json).objects().mapNotNull { o ->
        val number = o.text("GuideNumber"); val id = channelId(number); val url = o.text("URL")
        // Copy-protected channels only play in SiliconDust's own apps, if at all.
        if (id <= 0 || url.isEmpty() || o.optInt("DRM") != 0) return@mapNotNull null
        Channel(id, id, number, o.text("GuideName").trim(), epgId = number, url = url,
            categories = listOfNotNull("hd".takeIf { o.optInt("HD") != 0 }, "box".takeIf { o.optInt("Favorite") != 0 }))
    }.sortedBy { it.num }
    fun guideUrl(auth: String, full: Boolean) = "https://api.hdhomerun.com/api/" + (if (full) "xmltv" else "guide.php") + "?DeviceAuth=" + encode(auth)
    /** The short guide that every tuner may have. */
    fun shortGuide(json: String): Listing {
        val guide = HashMap<String, List<Programme>>(); val logos = HashMap<String, String>()
        for (c in JSONArray(json).objects()) {
            val number = c.text("GuideNumber")
            c.text("ImageURL").let { if (it.isNotEmpty()) logos[number] = it }
            val list = (c.optJSONArray("Guide") ?: continue).objects().map {
                Programme(it.optLong("StartTime"), it.optLong("EndTime"), it.text("Title"), it.text("EpisodeTitle"), it.text("Synopsis"), Epg.episodeLabel(it.text("EpisodeNumber")))
            }.toMutableList()
            if (list.isNotEmpty()) { Epg.tidy(list); guide[number] = list }
        }
        return Listing(guide, logos)
    }
    fun problem(header: String, tuners: Int): String = when (header.trim().take(3).toIntOrNull()) {
        null -> ""
        801 -> "The HDHomeRun no longer has this channel. Refresh the channels in Settings."
        804, 805 -> if (tuners > 1) "All $tuners HDHomeRun tuners are in use." else "The HDHomeRun tuner is in use."
        802, 811 -> "This channel is copy-protected or not part of your subscription."
        806, 807 -> "The HDHomeRun gets no signal on this channel."
        else -> "The HDHomeRun reported: ${header.trim()}"
    }
}

/** M3U playlists. */
object M3u {
    class Playlist(val valid: Boolean, val channels: List<Channel> = emptyList(), val categories: List<Category> = emptyList(), val guide: String = "")

    fun candidates(input: String): List<String> {
        val s = input.trim().replace(" ", "%20")
        if (s.isEmpty()) return emptyList()
        return (if ("://" in s) listOf(s) else listOf("https://$s", "http://$s"))
            .filter { it.startsWith("http://", true) || it.startsWith("https://", true) }
            .filter { it.substringAfter("://").takeWhile { c -> c != '/' }.isNotEmpty() }
    }
    // Only addresses that stream: a playlist from the internet has no business with local files.
    private val schemes = setOf("http", "https", "rtsp")
    private val recording = Regex("(^|/)(movie|series)/|\\.(mp4|mkv|avi|mov|m4v|wmv)$", RegexOption.IGNORE_CASE)

    /** key="value" pairs, also key='value' and key=value; the second part is what follows the comma after them. */
    fun attributes(t: String): Pair<Map<String, String>, String> {
        val out = HashMap<String, String>(); var i = 0; val n = t.length
        while (i < n && t[i] != ',') {
            if (t[i].isWhitespace()) { i++; continue }
            val start = i
            while (i < n && t[i] != '=' && t[i] != ',' && !t[i].isWhitespace()) i++
            if (i >= n || t[i] != '=') continue // the duration, or a stray word
            val key = t.substring(start, i).lowercase(); i++
            val value: String
            if (i < n && (t[i] == '"' || t[i] == '\'')) {
                val end = t.indexOf(t[i], i + 1).let { if (it < 0) n else it }
                value = t.substring(i + 1, maxOf(i + 1, end)); i = minOf(n, end + 1)
            } else {
                val from = i
                while (i < n && t[i] != ',' && !t[i].isWhitespace()) i++
                value = t.substring(from, i)
            }
            out[key] = value.trim()
        }
        return out to if (i < n) t.substring(i + 1).trim() else ""
    }
    // Addresses change with every token, so an id comes from what the channel is called. Never 0.
    private fun stableId(key: String, taken: MutableSet<Int>): Int {
        var salt = 0
        while (true) {
            val id = ByteBuffer.wrap(MessageDigest.getInstance("MD5").digest("$key\n${salt++}".toByteArray())).int and 0x7fffffff
            if (id != 0 && taken.add(id)) return id
        }
    }
    fun parse(reader: BufferedReader, base: String): Playlist {
        var valid = false; var guide = ""; var info = emptyMap<String, String>(); var title = ""; var group = ""; var agent = ""; var referrer = ""
        val taken = HashSet<Int>(); val groups = LinkedHashMap<String, String>(); val channels = ArrayList<Channel>(); var numbered = true
        for (raw in reader.lineSequence()) {
            val line = raw.trim().removePrefix("\ufeff")
            fun tag(name: String) = line.startsWith(name, true)
            when {
                line.isEmpty() -> {}
                tag("#EXT-X-") -> // not a list of channels but one stream
                    return Playlist(true, listOf(Channel(1, 1, "1", "Live stream", url = base)))
                tag("#EXTM3U") -> {
                    valid = true
                    val head = attributes(line.substring(7)).first
                    guide = listOf("x-tvg-url", "url-tvg", "tvg-url").firstNotNullOfOrNull { head[it]?.substringBefore(',')?.trim()?.ifEmpty { null } } ?: guide
                }
                tag("#EXTINF:") -> {
                    valid = true
                    attributes(line.substring(8)).let { info = it.first; title = it.second }
                    group = ""; agent = info["user-agent"] ?: ""; referrer = ""
                }
                tag("#EXTGRP:") -> group = line.substring(8).trim()
                tag("#EXTVLCOPT:http-user-agent=") -> agent = line.substring(27)
                tag("#EXTVLCOPT:http-referrer=") -> referrer = line.substring(25)
                line.startsWith("#") -> {}
                !valid -> return Playlist(false)
                else -> {
                    val bar = line.indexOf('|') // Kodi style: address|User-Agent=...&Referer=...
                    if (bar >= 0) for (part in line.substring(bar + 1).split('&')) {
                        val value = runCatching { URLDecoder.decode(part.substringAfter('=').replace("+", "%2B"), "UTF-8") }.getOrDefault("")
                        if (part.startsWith("user-agent=", true)) agent = value
                        else if (part.startsWith("referer=", true) || part.startsWith("referrer=", true)) referrer = value
                    }
                    var url = (if (bar < 0) line else line.substring(0, bar)).trim().replace(" ", "%20")
                    if ("://" !in url) url = runCatching { URI(base).resolve(url).toString() }.getOrDefault("")
                    val host = url.substringAfter("://", "").takeWhile { it != '/' && it != '?' }
                    if (host.isNotEmpty() && url.substringBefore("://").lowercase() in schemes
                        && !recording.containsMatchIn(url.substringAfter("://").substringAfter('/', "").substringBefore('?'))) {
                        fun get(a: String, b: String = "") = info[a]?.ifEmpty { null } ?: info[b] ?: ""
                        val number = get("tvg-chno", "channel-number")
                        var name = title.ifEmpty { get("tvg-name") }.ifEmpty { host.substringAfter('@').substringBefore(':') }
                        if (number.isNotEmpty() && name.startsWith("$number ")) name = name.substring(number.length + 1).trim()
                        numbered = numbered && number.toDoubleOrNull() != null
                        val mine = LinkedHashSet<String>()
                        for (g in group.ifEmpty { get("group-title") }.split(';').map { it.trim() }.filter { it.isNotEmpty() }) {
                            mine += "group:$g"; groups.getOrPut("group:$g") { g }
                        }
                        val epg = get("tvg-id", "channel-id")
                        channels += Channel(stableId("$epg\n$name", taken), channels.size + 1, number, name, get("tvg-logo", "logo"), epg,
                            get("tvg-name"), mine.toList(), url, agent, referrer)
                    }
                    info = emptyMap(); title = ""; group = ""; agent = ""; referrer = ""
                }
            }
        }
        if (numbered) channels.sortBy { it.number.toDouble() } else channels.forEach { it.number = it.num.toString() } // half a numbering is confusing
        return Playlist(valid, channels, if (groups.size == 1) emptyList() else groups.map { Category(it.key, it.value) }, guide)
    }
}
