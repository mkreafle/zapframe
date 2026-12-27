package net.shadoworks.zapper.tv

class Channel(
    val id: Int, val num: Int, var number: String, val name: String, var logo: String = "", var epgId: String = "",
    val epgName: String = "", val categories: List<String> = emptyList(), val url: String = "",
    val userAgent: String = "", val referrer: String = "",
)
class Category(val id: String, val name: String)
class Programme(val start: Long, var stop: Long, val title: String, val subtitle: String, val desc: String, val episode: String) {
    /** Number and name of the episode, as far as they are known. */
    val episodeLine get() = listOf(episode, subtitle).filter { it.isNotEmpty() }.joinToString(" · ")
}
class Listing(
    val guide: Map<String, List<Programme>> = emptyMap(), // by channel id, sorted by start
    val logos: Map<String, String> = emptyMap(),
    val names: Map<String, String> = emptyMap(), // simplified channel name to channel id
)

fun List<Programme>.indexAt(time: Long): Int {
    var low = 0; var high = size
    while (low < high) { val mid = (low + high) / 2; if (this[mid].start <= time) low = mid + 1 else high = mid }
    return if (low > 0 && time < this[low - 1].stop) low - 1 else -1
}
