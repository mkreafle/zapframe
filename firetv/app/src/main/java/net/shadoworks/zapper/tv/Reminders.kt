package net.shadoworks.zapper.tv

import org.json.JSONArray
import org.json.JSONObject

/** A programme on a channel, as found by a search or kept as a reminder. Without a start it is the channel itself. */
class Entry(
    val source: String, val channel: Int, val number: String, val name: String, val logo: String,
    val start: Long = 0, val stop: Long = 0, val title: String = "", val subtitle: String = "", val desc: String = "",
) {
    constructor(source: String, c: Channel, p: Programme) : this(source, c.id, c.number, c.name, c.logo, p.start, p.stop, p.title, p.episodeLine, p.desc)
    fun same(o: Entry) = source == o.source && channel == o.channel && start == o.start
}

object Reminders {
    const val LEAD = 30L // seconds before the start

    fun save(list: List<Entry>) = JSONArray(list.map {
        JSONObject().put("source", it.source).put("channel", it.channel).put("number", it.number).put("name", it.name).put("logo", it.logo)
            .put("start", it.start).put("stop", it.stop).put("title", it.title).put("subtitle", it.subtitle).put("desc", it.desc)
    }).toString()

    fun load(json: String): List<Entry> {
        val a = runCatching { JSONArray(json) }.getOrNull() ?: return emptyList()
        return (0 until a.length()).mapNotNull { a.optJSONObject(it) }.map { o ->
            Entry(o.optString("source"), o.optInt("channel"), o.optString("number"), o.optString("name"), o.optString("logo"),
                o.optLong("start"), o.optLong("stop"), o.optString("title"), o.optString("subtitle"), o.optString("desc"))
        }.filter { it.channel != 0 && it.start > 0 && it.stop > it.start }.sortedBy { it.start }
    }

    /** Those to announce now, and those still to come. What has already ended is in neither. */
    fun due(list: List<Entry>, now: Long): Pair<List<Entry>, List<Entry>> {
        val (due, later) = list.partition { it.start - LEAD <= now }
        return due.filter { it.stop > now } to later
    }
}

/** Channels by name or number first, then programmes by title or episode: what is on now, then by start. */
fun search(source: String, channels: List<Channel>, guide: Map<String, List<Programme>>, text: String, now: Long, most: Int = 200): List<Entry> {
    val words = text.split(' ').filter { it.isNotEmpty() }
    if (words.isEmpty()) return emptyList()
    fun matches(s: String) = words.all { s.contains(it, true) }
    val names = ArrayList<Entry>(); val found = ArrayList<Pair<Channel, Programme>>()
    for (c in channels) {
        if (matches(c.name) || c.number == text.trim()) names += Entry(source, c.id, c.number, c.name, c.logo)
        for (p in guide[c.epgId] ?: continue) if (p.stop > now && (matches(p.title) || matches(p.subtitle))) found += c to p
    }
    found.sortBy { maxOf(it.second.start, now) }
    return (names.take(most) + found.take(most).map { (c, p) -> Entry(source, c, p) }).take(most)
}
