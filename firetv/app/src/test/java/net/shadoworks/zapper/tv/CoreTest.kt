package net.shadoworks.zapper.tv

import org.junit.Assert.*
import org.junit.Test

class CoreTest {
    private fun xml(s: String, byNumber: Boolean = false, from: Long = 0, to: Long = Long.MAX_VALUE) = Epg.parse(s.byteInputStream(), byNumber, from, to)
    private fun m3u(s: String) = M3u.parse(s.reader().buffered(), "http://h/dir/list.m3u")

    @Test fun times() {
        assertEquals(0, Epg.parseTime("19700101000000 +0000"))
        assertEquals(1798311600, Epg.parseTime("20261226190000 +0000"))
        assertEquals(1798311600, Epg.parseTime("20261226140000 -0500"))
        assertEquals(1798311600, Epg.parseTime("202612261900"))
        assertEquals(951782400, Epg.parseTime("20000229000000"))
        for (bad in listOf("", "2026", "20261326190000", "abc")) assertEquals(0, Epg.parseTime(bad))
    }
    @Test fun episodes() {
        for ((a, b) in listOf("S03E02" to "S3 E2", "2.1." to "S3 E2", " 2 . 1/22 . 0/1 " to "S3 E2", ".5." to "E6", "S2004E04" to "S2004 E4",
            "" to "", ".." to "", "EP02911629.0012" to "", "2." to "", "1x05x" to "", "S1" to "")) assertEquals(b, Epg.episodeLabel(a))
        assertEquals("S3 E2 · Seth", Programme(0, 1, "", "Seth", "", "S3 E2").episodeLine)
    }
    @Test fun guide() {
        val g = xml("""<?xml version="1.0"?><!DOCTYPE tv SYSTEM "xmltv.dtd"><tv><channel id="a"><display-name>Fox HD</display-name><icon src="http://l"/></channel>
            <programme channel="a" start="20261226190000 +0000" stop="20261226210000 +0000"><title>One &amp; <b>two</b></title><title>Zwei</title><sub-title>S</sub-title>
            <episode-num system="dd_progid">EP1.0012x</episode-num><episode-num system="xmltv_ns">2.1.</episode-num><credits><actor>N</actor></credits></programme>
            <programme channel="a" start="20261226200000 +0000"><title>Next</title></programme></tv>""")
        val list = g.guide["a"]!!
        assertEquals("One & two", list[0].title); assertEquals("S3 E2 · S", list[0].episodeLine)
        assertEquals(list[1].start, list[0].stop) // overlap ends where the next begins
        assertEquals(1800, list[1].stop - list[1].start)
        assertEquals("a", g.names["foxhd"]); assertEquals("http://l", g.logos["a"])
        assertEquals(0, list.indexAt(1798311600)); assertEquals(-1, list.indexAt(1798311599)); assertEquals(1, list.indexAt(1798315200)); assertEquals(-1, list.indexAt(1798317000))
    }
    @Test fun guideWindowDamageAndNumbers() {
        val p = """<programme channel="US1" start="20261226190000" stop="20261226200000"><title>T</title></programme>"""
        assertTrue(xml("<tv>$p</tv>", from = 1798315200).guide.isEmpty())
        assertTrue(xml("<tv>$p</tv>", to = 1798311600).guide.isEmpty())
        assertEquals(1, xml("<tv>$p<programme channel=").guide.size)
        assertTrue(runCatching { xml("not a guide") }.isFailure)
        val n = xml("<tv><channel id='US1'><display-name>A</display-name><lcn>10.1</lcn><icon src='http://l'/></channel>$p</tv>", true)
        assertEquals("T", n.guide["10.1"]!![0].title); assertEquals("http://l", n.logos["10.1"])
    }
    @Test fun tuner() {
        val c = Hdhr.channels("""[{"GuideNumber":"10.2","GuideName":"B","URL":"http://t/2","HD":1},{"GuideNumber":"9","GuideName":"A","URL":"http://t/1"},{"GuideNumber":"11","URL":"x","DRM":1}]""")
        assertEquals(listOf("9", "10.2"), c.map { it.number }); assertEquals(100002, c[1].id); assertEquals(listOf("hd"), c[1].categories)
        assertEquals("http://192.168.1.20", Hdhr.address(" 192.168.1.20 ")); assertEquals("http://t:81", Hdhr.address("http://t:81/x")); assertEquals("", Hdhr.address("https://x")); assertEquals("", Hdhr.address(""))
        assertTrue("3" in Hdhr.problem("805 All Tuners In Use", 3)); assertEquals("", Hdhr.problem("", 3))
        val g = Hdhr.shortGuide("""[{"GuideNumber":"10","ImageURL":"http://l","Guide":[{"StartTime":100,"EndTime":200,"Title":"T","EpisodeTitle":"E","EpisodeNumber":"S2004E04"}]}]""")
        assertEquals("S2004 E4 · E", g.guide["10"]!![0].episodeLine)
        assertNull(Hdhr.device("{}", "")); assertEquals(3, Hdhr.device("""{"DeviceID":"1","LineupURL":"x","TunerCount":3}""", "http://t")!!.tuners)
    }
    @Test fun discovery() {
        val q = Hdhr.request(); assertEquals(20, q.size); assertEquals("", Hdhr.reply(q))
        val url = "http://10.1.2.3:80".toByteArray()
        val body = byteArrayOf(0, 3, 0, (url.size + 2).toByte(), 0x2a, url.size.toByte()) + url
        val crc = java.util.zip.CRC32().apply { update(body) }.value
        val packet = body + ByteArray(4) { (crc shr (8 * it)).toByte() }
        assertEquals("http://10.1.2.3", Hdhr.reply(packet))
        packet[8] = 1; assertEquals("", Hdhr.reply(packet)); for (n in 0..8) Hdhr.reply(packet, n)
    }
    @Test fun servers() {
        assertEquals("https://e.com", Xtream.server("e.com/")); assertEquals("http://e.com:8080/a", Xtream.server("http://e.com:8080/a/get.php?username=x"))
        for (bad in listOf("", "ftp://x", "http://")) assertEquals("", Xtream.server(bad))
        assertEquals("s/live/a%20b/c%2F/5.ts", Xtream.stream("s", "a b", "c/", 5, "ts"))
        assertEquals("", Xtream.problem("""{"user_info":{"auth":1,"status":"Active"}}"""))
        for (bad in listOf("", "[]", "{}", """{"user_info":{"auth":0}}""", """{"user_info":{"auth":1,"status":"Expired"}}""")) assertNotEquals("", Xtream.problem(bad))
        val c = Xtream.channels("""[{"num":"2","stream_id":"7","name":"B","category_id":"3","stream_icon":null},{"num":1,"stream_id":6,"name":"A","category_ids":[1,2]},{"num":3}]""")
        assertEquals(listOf(6, 7), c.map { it.id }); assertEquals(listOf("1", "2"), c[0].categories); assertEquals("", c[1].logo)
    }
    @Test fun playlists() {
        val p = m3u("""#EXTM3U x-tvg-url="http://g/a.xml,http://g/b.xml"
#EXTINF:-1 tvg-id="n.1" tvg-chno="12" tvg-logo='http://l' group-title="News;World",12 News, Late
#EXTVLCOPT:http-user-agent=UA
http://h/a.ts?t=1
#EXTINF:-1 tvg-chno=3 group-title="Kids",Kids
b.ts|User-Agent=X%20Y&Referer=http://r
#EXTINF:-1,Film
http://h/movie/1.mp4
#EXTINF:-1,Bad
file:///etc/passwd""")
        assertTrue(p.valid); assertEquals("http://g/a.xml", p.guide); assertEquals(listOf("3", "12"), p.channels.map { it.number })
        val (kids, news) = p.channels
        assertEquals("News, Late", news.name); assertEquals("UA", news.userAgent); assertEquals(listOf("group:News", "group:World"), news.categories)
        assertEquals("http://h/dir/b.ts", kids.url); assertEquals("X Y", kids.userAgent); assertEquals("http://r", kids.referrer)
        assertEquals(3, p.categories.size)
        assertEquals(kids.id, m3u("#EXTM3U\n#EXTINF:-1,Kids\nhttp://other/x").channels[0].id)
        assertEquals("http://h/dir/list.m3u", m3u("#EXTM3U\n#EXT-X-VERSION:3\nseg.ts").channels[0].url)
        assertFalse(m3u("<html>").valid); assertFalse(m3u("").valid)
        assertEquals(listOf("https://a/b", "http://a/b"), M3u.candidates("a/b")); assertTrue(M3u.candidates("ftp://a").isEmpty())
    }
    @Test fun reminders() {
        fun e(start: Long, stop: Long, source: String = "iptv") = Entry(source, 5, "5.1", "Five", "l", start, stop, "T \"q\"", "S1 E2", "d")
        val back = Reminders.load(Reminders.save(listOf(e(500, 600), e(100, 200, "hdhr"))))
        assertEquals(listOf(100L, 500L), back.map { it.start }); assertTrue(back[1].same(e(500, 600))); assertFalse(back[0].same(e(100, 200)))
        assertEquals("T \"q\"", back[0].title); assertEquals("5.1", back[0].number)
        for (bad in listOf("", "{}", "[1]", """[{"channel":1,"start":5,"stop":5}]""")) assertTrue(Reminders.load(bad).isEmpty())
        val (due, later) = Reminders.due(listOf(e(10, 20), e(100, 200), e(130, 200), e(131, 200)), 100)
        assertEquals(listOf(100L, 130L), due.map { it.start }); assertEquals(listOf(131L), later.map { it.start }) // what has ended is dropped
    }
    @Test fun searching() {
        fun p(start: Long, stop: Long, title: String, sub: String = "") = Programme(start, stop, title, sub, "football", "")
        val channels = listOf(Channel(1, 1, "1", "News", epgId = "a"), Channel(2, 2, "2", "Football TV", epgId = "b"))
        val guide = mapOf("a" to listOf(p(0, 50, "Football"), p(50, 150, "NFL Football", "A at B"), p(150, 200, "Weather")), "b" to listOf(p(20, 120, "College football"), p(120, 300, "Talk", "All Football")))
        fun find(s: String, most: Int = 200) = search("m3u", channels, guide, s, 100, most).map { it.channel to it.start }
        assertEquals(listOf(2 to 0L, 1 to 50L, 2 to 20L, 2 to 120L), find("football"))
        assertEquals(listOf(1 to 50L), find(" FOOTBALL  nfl ")); assertEquals(listOf(1 to 0L), find("1")); assertEquals(2, find("football", 2).size)
        assertTrue(find("  ").isEmpty()); assertTrue(find("xyz").isEmpty())
    }
}
