package net.shadoworks.zapper.tv

import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import java.io.File
import java.net.ServerSocket
import java.nio.file.Files
import kotlin.concurrent.thread

class TapeTest {
    /** Packets that carry their number, with tables and a marked key frame every [key]th. */
    private fun packets(from: Int, n: Int, key: Int = 50) = ByteArray(n * 188).also { b ->
        for (k in 0 until n) {
            val i = k * 188; val no = from + k
            b[i] = 0x47; b[i + 1] = 1; b[i + 2] = 1; b[i + 3] = 0x10
            for (j in 0..3) b[i + 100 + j] = (no shr (8 * j)).toByte()
            when (no % key) {
                0 -> { b[i + 1] = 0x40; b[i + 2] = 0; byteArrayOf(0, 0, 0xb0.toByte(), 13, 0, 1, 0xc1.toByte(), 0, 0, 0, 1, 0xe1.toByte(), 0).copyInto(b, i + 4) } // PMT on 0x100
                1 -> { b[i + 1] = 0x41; b[i + 2] = 0; byteArrayOf(0, 2, 0xb0.toByte(), 18).copyInto(b, i + 4) }
                2 -> { b[i + 1] = 0x41; b[i + 3] = 0x30; b[i + 4] = 1; b[i + 5] = 0x40; byteArrayOf(0, 0, 1, 0xe0.toByte()).copyInto(b, i + 6) }
            }
        }
    }
    private fun number(b: ByteArray, i: Int) = (0..3).sumOf { (b[i + 100 + it].toInt() and 0xff) shl (8 * it) }
    private fun Tape.all(from: Long, to: Long): ByteArray { val out = ByteArray((to - from).toInt()); var at = 0; while (at < out.size) { val n = read(from + at, out, at, out.size - at, from); if (n < 0) return out.copyOf(at); at += n }; return out }

    @Test fun oddPiecesAndRubbish() {
        val t = Tape(8L shl 20); val all = packets(0, 1000); var i = 0; var step = 1
        t.append(byteArrayOf(1, 2, 3), 3, 0) // before the first packet
        while (i < all.size) { val n = minOf(step, all.size - i); t.append(all.copyOfRange(i, i + n), n, i / 100L); i += n; step = (step * 7 + 3) % 5000 + 1 }
        assertEquals(all.size.toLong(), t.end); assertArrayEquals(all, t.all(0, t.end))
    }
    @Test fun keyFramesTablesAndCuts() {
        val t = Tape(8L shl 20)
        for (k in 0 until 10) t.append(packets(k * 50, 50), 50 * 188, k * 1000L)
        assertEquals(2 + 50 * 4, (t.startAt(4300) / 188).toInt()); assertEquals(4000, t.timeAt(t.startAt(4300)))
        assertEquals(376, t.tables(t.startAt(4300)).size); assertEquals(0, t.tables(-1).size)
        t.cut(); val cut = t.end
        t.append(packets(900, 50), 50 * 188, 20000)
        assertEquals(cut, t.cutAfter(0)); assertEquals(-1, t.cutAfter(cut)); assertEquals(cut, t.lastCut)
        val b = ByteArray(188); assertEquals(-1, t.read(cut, b, 0, 188, 0)); assertEquals(188, t.read(cut, b, 0, 188, cut)); assertEquals(900, number(b, 0))
        assertEquals(0, t.tables(cut).size.coerceAtMost(0))
    }
    @Test fun memoryOnly() {
        val t = Tape(4L * Tape.PIECE); val one = Tape.PIECE / 188
        for (k in 0 until 10) t.append(packets(k * one, one), Tape.PIECE, k * 1000L)
        assertTrue(t.begin >= 5L * Tape.PIECE); assertEquals(10L * Tape.PIECE, t.end)
        val b = ByteArray(188); t.read(t.begin, b, 0, 188, t.begin); assertEquals((t.begin / 188).toInt(), number(b, 0))
        assertThrows(Tape.Gone::class.java) { t.read(0, b, 0, 188, 0) }
        assertTrue(t.beginTime in 5000..6000)
    }
    @Test fun storageOncePaused() {
        val dir = Files.createTempDirectory("tape").toFile(); File(dir, "live-9.ts").writeText("old")
        val t = Tape(3L * Tape.PIECE, dir, 6L * Tape.PIECE); val one = Tape.PIECE / 188
        fun add(k: Int) = t.append(packets(k * one, one), Tape.PIECE, k * 1000L)
        for (k in 0 until 6) add(k)
        assertEquals(0, dir.list()!!.size); val from = t.begin
        t.keep = true
        for (k in 6 until 10) add(k)
        assertEquals(from, t.begin); assertEquals(4, dir.list()!!.size) // nothing is lost from then on
        val b = t.all(from, t.end); for (i in b.indices step 188) assertEquals((from / 188).toInt() + i / 188, number(b, i))
        for (k in 10 until 20) add(k)
        assertTrue(dir.list()!!.size <= 6); assertTrue(t.begin > from); assertEquals(9L * Tape.PIECE, t.end - t.begin)
        t.close(); assertEquals(0, dir.list()!!.size)
    }
    @Test fun fullStorage() {
        val t = Tape(3L * Tape.PIECE, File("/proc/nothing"), 6L shl 30); t.keep = true; val one = Tape.PIECE / 188
        for (k in 0 until 8) t.append(packets(k * one, one), Tape.PIECE, k * 1000L)
        assertEquals(3L * Tape.PIECE, t.end - t.begin)
    }
    @Test fun readerWaits() {
        val t = Tape(8L shl 20); var got = 0; val b = ByteArray(188)
        val r = thread { got = t.read(0, b, 0, 188, 0) }
        Thread.sleep(50); t.append(packets(7, 1), 188, 0); r.join(2000); assertEquals(188, got); assertEquals(7, number(b, 0))
        var stopped = false; val w = thread { try { t.read(188, b, 0, 188, 0) } catch (_: InterruptedException) { stopped = true } }
        Thread.sleep(50); w.interrupt(); w.join(2000); assertTrue(stopped)
    }
    @Test fun feedReconnects() {
        val server = ServerSocket(0); var calls = 0
        thread(isDaemon = true) { while (true) { val s = server.accept(); s.getInputStream().read(ByteArray(2000)); val n = calls++
            s.getOutputStream().apply { if (n == 0) write("HTTP/1.1 302 Found\r\nLocation: /b\r\nContent-Length: 0\r\n\r\n".toByteArray()) else { write("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n".toByteArray()); write(packets(n * 1000, 100)) }; flush() }; s.close() } }
        val t = Tape(8L shl 20); val events = java.util.Collections.synchronizedList(ArrayList<Feed.Event>())
        val f = Feed(t, "http://127.0.0.1:${server.localPort}/a", "x", "") { events += it }
        val until = System.currentTimeMillis() + 8000; while (t.end < 200 * 188 && System.currentTimeMillis() < until) Thread.sleep(20)
        f.stop(); server.close()
        assertTrue(events[0] is Feed.Event.Flowing); assertTrue(events[1] is Feed.Event.Lost); assertTrue(events[2] is Feed.Event.Flowing)
    }
    @Test fun feedKeepsAtAnUnreachableServer() {
        val port = ServerSocket(0).use { it.localPort }; val events = java.util.Collections.synchronizedList(ArrayList<Feed.Event>())
        val f = Feed(Tape(8L shl 20), "http://127.0.0.1:$port/", "x", "") { events += it }
        val until = System.currentTimeMillis() + 8000; while (events.size < 4 && System.currentTimeMillis() < until) Thread.sleep(20)
        f.stop(); assertEquals(4, events.size); assertTrue(events.all { it is Feed.Event.Lost }) // it may still have the format
    }
    @Test fun feedLeavesTheRest() {
        val server = ServerSocket(0)
        thread(isDaemon = true) { val s = server.accept(); s.getInputStream().read(ByteArray(2000)); s.getOutputStream().write(("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n#EXTM3U\n" + "x".repeat(2000)).toByteArray()); s.close() }
        var e: Feed.Event? = null; val f = Feed(Tape(8L shl 20), "http://127.0.0.1:${server.localPort}/", "x", "") { e = it }
        val until = System.currentTimeMillis() + 4000; while (e == null && System.currentTimeMillis() < until) Thread.sleep(20)
        assertTrue(e is Feed.Event.Unsuitable); f.stop(); server.close()
    }

    @Test fun recorderState() {
        val s = Recordings.State(JSONObject("""{"name":"Tower","code":"123456","free":5000000000,"margin":1,"devices":[{"id":"a","name":"","you":true}],"series":[{"id":"s","title":"T","source":"hdhr","channel":5,"onlyNew":true}],
            "recordings":[{"id":"r","state":4,"size":10,"began":100,"ended":160,"start":90,"stop":170,"title":"T","breaks":[10,20.5,30,40]},{"id":"q","state":0},{"id":"z","state":99}]}"""))
        assertEquals(listOf(10f to 20.5f, 30f to 40f), s.list[0].breaks); assertEquals(60L, s.list[0].seconds); assertTrue(s.list[0].playable); assertFalse(s.list[1].playable)
        assertEquals(Recording.State.FAILED, s.list[2].state); assertEquals("Unnamed device", s.devices[0].name); assertTrue(s.series[0].onlyNew); assertEquals(-1, Recordings.State().free)
    }
    @Test fun recorderAddress() {
        for ((a, b) in listOf(" tower " to "http://tower:47853", "10.1.1.1:99/x?y" to "http://10.1.1.1:99", "https://tv.example.org" to "https://tv.example.org", "ftp://x" to "", "" to "")) assertEquals(b, Recordings.address(a))
        assertEquals("tower", Recordings.host("http://tower:47853"))
    }
    @Test fun busyTuners() {
        fun r(channel: Int, from: Long, to: Long, state: Int = 0) = Recording(JSONObject().put("source", "hdhr").put("channel", channel).put("start", from).put("stop", to).put("state", state))
        val list = listOf(r(1, 1000, 2000), r(2, 1500, 2500), r(3, 1000, 2000, 4))
        fun ask(channel: Int, from: Long, to: Long, tuners: Int = 2, margin: Int = 0) = Recordings.conflict(list, "hdhr", channel, from, to, tuners, margin)
        assertTrue("2" in ask(9, 1600, 1900)); assertEquals("", ask(9, 1600, 1900, 3)); assertEquals("", ask(1, 1600, 1900)); assertEquals("", ask(9, 2000, 2500)); assertTrue(ask(9, 2000, 2500, margin = 1).isNotEmpty())
        assertEquals("", Recordings.conflict(list, "iptv", 9, 1600, 1900, 1, 0))
    }
}
