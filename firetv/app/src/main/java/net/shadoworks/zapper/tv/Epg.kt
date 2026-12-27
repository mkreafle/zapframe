package net.shadoworks.zapper.tv

import org.xml.sax.Attributes
import org.xml.sax.InputSource
import org.xml.sax.SAXException
import org.xml.sax.helpers.DefaultHandler
import java.io.BufferedInputStream
import java.io.InputStream
import java.io.StringReader
import java.util.zip.GZIPInputStream
import javax.xml.parsers.SAXParserFactory

/** Reads XMLTV guides as a stream: they can be far bigger than a stick's memory. */
object Epg {
    private const val LONGEST = 400 // characters kept of a description

    fun parseTime(text: String): Long {
        val s = text.trim()
        val digits = s.indexOfFirst { !it.isDigit() }.let { if (it < 0) s.length else it }
        if (digits < 12) return 0
        val d = s.take(minOf(digits, 14)).padEnd(14, '0')
        fun n(from: Int, to: Int) = d.substring(from, to).toInt()
        val year = n(0, 4); val month = n(4, 6); val day = n(6, 8); val h = n(8, 10); val m = n(10, 12); val sec = n(12, 14)
        if (month !in 1..12 || day !in 1..31 || h > 23 || m > 59 || sec > 60) return 0
        // Days since 1970, by counting years from March.
        val y = (if (month <= 2) year - 1 else year).toLong()
        val era = Math.floorDiv(y, 400L); val yoe = y - era * 400
        val doy = (153 * (month + (if (month > 2) -3 else 9)) + 2) / 5 + day - 1
        val days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468
        var secs = days * 86400 + h * 3600 + m * 60 + sec
        val zone = s.substring(digits).trim()
        if (zone.length >= 5 && (zone[0] == '+' || zone[0] == '-')) {
            val offset = (zone.substring(1, 3).toIntOrNull() ?: 0) * 3600 + (zone.substring(3, 5).toIntOrNull() ?: 0) * 60
            secs += if (zone[0] == '+') -offset else offset
        }
        return secs
    }

    private val printed = Regex("^S(\\d{1,4})\\s*E(\\d{1,4})$", RegexOption.IGNORE_CASE)
    private val counted = Regex("^(\\d{0,5})(?:/\\d*)?\\.(\\d{1,5})(?:/\\d*)?(?:\\.[\\d/]*)?$")

    /** From "S03E02" or XMLTV's zero-based "2.1.0/1". */
    fun episodeLabel(text: String): String {
        printed.find(text.trim())?.let { return "S${it.groupValues[1].toInt()} E${it.groupValues[2].toInt()}" }
        val m = counted.find(text.filterNot { it.isWhitespace() }) ?: return ""
        val episode = "E${m.groupValues[2].toInt() + 1}"
        return if (m.groupValues[1].isEmpty()) episode else "S${m.groupValues[1].toInt() + 1} $episode"
    }

    fun nameKey(name: String) = buildString { for (c in name) if (c.isLetterOrDigit() || c == '+') append(c.lowercaseChar()) }

    fun plain(input: InputStream): InputStream {
        val b = if (input.markSupported()) input else BufferedInputStream(input, 1 shl 16)
        b.mark(2); val first = b.read(); val second = b.read(); b.reset()
        return if (first == 0x1f && second == 0x8b) GZIPInputStream(b, 1 shl 16) else b
    }

    /** Keeps programmes that overlap [from, to]. With [byNumber] (HDHomeRun) channels are known by their number. */
    fun parse(input: InputStream, byNumber: Boolean = false, from: Long = 0, to: Long = Long.MAX_VALUE): Listing {
        val guide = HashMap<String, MutableList<Programme>>()
        val logos = HashMap<String, String>(); val names = HashMap<String, String>()
        val numbers = HashMap<String, MutableList<String>>()
        val known = HashMap<String, String>() // titles repeat a lot, so share them
        val handler = object : DefaultHandler() {
            val text = StringBuilder(); var depth = 0; var keep = false
            var channel: String? = null; var logo = ""; var programme = ""; var inside = false
            var start = 0L; var stop = 0L; var title = ""; var subtitle = ""; var desc = ""; var episode = ""
            override fun resolveEntity(publicId: String?, systemId: String?) = InputSource(StringReader("")) // never fetch a DTD
            override fun startElement(uri: String?, local: String?, name: String, a: Attributes) {
                depth++
                if (depth == 2) {
                    channel = null; inside = false
                    if (name == "channel") { channel = a.getValue("id") ?: ""; logo = "" }
                    else if (name == "programme") {
                        programme = a.getValue("channel") ?: ""; start = parseTime(a.getValue("start") ?: ""); stop = parseTime(a.getValue("stop") ?: "")
                        inside = programme.isNotEmpty() && start > 0 && start < to && (stop > from || stop <= start)
                        title = ""; subtitle = ""; desc = ""; episode = ""
                    }
                } else if (depth == 3) {
                    text.setLength(0)
                    keep = channel != null || inside
                    if (channel != null && name == "icon" && logo.isEmpty()) logo = a.getValue("src") ?: ""
                }
            }
            override fun characters(c: CharArray, at: Int, n: Int) { if (keep && depth >= 3 && text.length < 4000) text.append(c, at, n) }
            override fun endElement(uri: String?, local: String?, name: String) {
                if (depth == 3 && keep) {
                    val s = text.toString().trim(); val c = channel
                    if (c != null) {
                        if (name == "display-name") nameKey(s).let { if (it.isNotEmpty() && it !in names) names[it] = c }
                        else if (name == "lcn") numbers.getOrPut(c) { mutableListOf() } += s
                    } else when (name) { // several languages may be present; the first one wins
                        "title" -> if (title.isEmpty()) title = known.getOrPut(s) { s }
                        "sub-title" -> if (subtitle.isEmpty()) subtitle = s
                        "desc" -> if (desc.isEmpty()) desc = if (s.length > LONGEST) s.take(LONGEST).substringBeforeLast(' ') + "…" else s
                        "episode-num" -> if (episode.isEmpty()) episode = episodeLabel(s)
                    }
                    keep = false
                } else if (depth == 2) {
                    channel?.let { if (logo.isNotEmpty()) logos[it] = logo }
                    if (inside) guide.getOrPut(programme) { mutableListOf() } += Programme(start, stop, title, subtitle, desc, episode)
                    channel = null; inside = false
                }
                depth--
            }
        }
        try {
            SAXParserFactory.newInstance().newSAXParser().parse(InputSource(plain(input)), handler)
        } catch (e: SAXException) {
            if (guide.isEmpty()) throw e // a guide with a damaged end is still worth having
        }
        guide.values.forEach(::tidy)
        if (!byNumber) return Listing(guide, logos, names)
        val numbered = HashMap<String, List<Programme>>(); val pictures = HashMap<String, String>()
        for ((id, all) in numbers) for (n in all) { guide[id]?.let { numbered[n] = it }; logos[id]?.let { pictures[n] = it } }
        return Listing(numbered, pictures)
    }

    /** A missing or overlapping stop time ends where the next programme begins. */
    fun tidy(list: MutableList<Programme>) {
        list.sortBy { it.start }
        for (i in list.indices) {
            val p = list[i]; val next = if (i + 1 < list.size) list[i + 1].start else 0
            if (p.stop <= p.start) p.stop = if (next > p.start) next else p.start + 1800
            if (next > p.start && p.stop > next) p.stop = next
        }
    }
}
