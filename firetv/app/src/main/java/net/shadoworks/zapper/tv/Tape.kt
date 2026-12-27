package net.shadoworks.zapper.tv

import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.util.TreeMap

/**
 * The last stretch of a live MPEG transport stream, written at one end and read anywhere. It lives in memory. While
 * [keep] is set, what no longer fits there goes to [dir], up to [most] bytes; otherwise the oldest part is dropped,
 * because writing all day long would wear out a stick's storage.
 */
class Tape(private val memory: Long, private val dir: File? = null, private val most: Long = 0) {
    private class Piece(val at: Long, var data: ByteArray?) { var size = 0; var file: File? = null }
    private class Mark(val at: Long, val time: Long, val key: Boolean)
    class Gone : IOException("This part is no longer there")

    @Volatile var keep = false
    private val lock = Object()
    private val pieces = ArrayDeque<Piece>()
    private val marks = ArrayDeque<Mark>()
    private val cuts = ArrayDeque<Long>()
    private val tables = TreeMap<Long, ByteArray>() // from which offset
    private var spare: ByteArray? = null // saves allocating a megabyte every second
    private val rest = ByteArray(PACKET); private var resting = 0 // an unfinished packet
    private var pat: ByteArray? = null; private var pmt: ByteArray? = null; private var pmtPid = -1
    private var closed = false; private var number = 0; private var open: Pair<File, RandomAccessFile>? = null
    private var last = 0L; private var stop = 0L

    init { if (dir != null) { dir.mkdirs(); dir.listFiles()?.forEach { it.delete() } } } // left over from a run that didn't end well

    val begin: Long get() = synchronized(lock) { pieces.firstOrNull()?.at ?: 0 }
    val end: Long get() = synchronized(lock) { stop }
    val beginTime: Long get() = synchronized(lock) { marks.firstOrNull()?.time ?: 0 }
    val endTime: Long get() = synchronized(lock) { last }
    val lastCut: Long get() = synchronized(lock) { cuts.lastOrNull() ?: 0 }

    /** Any amount; [now] in ms. Only one thread may write. */
    fun append(data: ByteArray, size: Int, now: Long) {
        synchronized(lock) {
            if (closed) return
            var i = 0
            if (resting > 0) {
                val n = minOf(PACKET - resting, size); System.arraycopy(data, 0, rest, resting, n); resting += n; i = n
                if (resting < PACKET) return
                resting = 0
                if (i < size && data[i] != SYNC) i = 0 // it wasn't a packet after all
                else put(rest, 0, now)
            }
            while (size - i >= PACKET) {
                // Bytes that don't belong to a packet are dropped, so that every offset is the start of one.
                if (data[i] != SYNC || (size - i > PACKET && data[i + PACKET] != SYNC)) { i++; continue }
                put(data, i, now); i += PACKET
            }
            while (i < size && data[i] != SYNC) i++
            if (i < size) { resting = size - i; System.arraycopy(data, i, rest, 0, resting) }
            last = now
            lock.notifyAll()
        }
        trim()
    }
    private fun put(from: ByteArray, i: Int, now: Long) {
        look(from, i, now)
        if (marks.isEmpty() || now - marks.last().time >= 500) marks.addLast(Mark(stop, now, false))
        var p = pieces.lastOrNull()
        if (p == null || p.size + PACKET > PIECE || p.data == null) { p = Piece(stop, spare ?: ByteArray(PIECE)); spare = null; pieces.addLast(p) }
        System.arraycopy(from, i, p.data!!, p.size, PACKET); p.size += PACKET; stop += PACKET
    }
    /** Finds the tables and the key frames. Streams that don't mark key frames only get the half-second marks. */
    private fun look(b: ByteArray, i: Int, now: Long) {
        fun u(k: Int) = b[k].toInt() and 0xff
        if (u(i + 1) and 0x40 == 0) return
        val pid = (u(i + 1) and 0x1f shl 8) or u(i + 2)
        val adaptation = if (u(i + 3) and 0x20 != 0) 1 + u(i + 4) else 0
        val end = i + PACKET; var s = i + 4 + adaptation
        if (s + 4 >= end) return
        if ((pid == 0 || pid == pmtPid) && u(i + 3) and 0x10 != 0) {
            s += 1 + u(s)
            if (s + 3 > end) return
            val stops = s + 3 + ((u(s + 1) and 15 shl 8) or u(s + 2))
            if (pid == 0) {
                var e = s + 8
                while (e + 4 <= end && e + 4 <= stops - 4) { if (u(e) or u(e + 1) != 0) { pmtPid = (u(e + 2) and 0x1f shl 8) or u(e + 3); break }; e += 4 }
                pat = b.copyOfRange(i, end)
            } else pmt = if (stops <= end) b.copyOfRange(i, end) else null // only tables that fit in one packet
            val both = (pat ?: return) + (pmt ?: return)
            both[3] = 0x10; both[PACKET + 3] = 0x10 // the counters go up all the time
            if (tables.isEmpty() || !tables.lastEntry()!!.value.contentEquals(both)) tables[stop] = both
        } else if (adaptation > 1 && u(i + 5) and 0x40 != 0 && b[s].toInt() == 0 && b[s + 1].toInt() == 0 && u(s + 2) == 1 && u(s + 3) and 0xf0 == 0xe0)
            marks.addLast(Mark(stop, now, true)) // video only: sound may be marked as well
    }

    private fun trim() {
        val limit = maxOf(2, (memory / PIECE).toInt())
        while (true) {
            // Writing happens beside the lock: only this thread changes the pieces.
            val old = synchronized(lock) { if (pieces.count { it.data != null } <= limit) null else pieces.first { it.data != null } } ?: break
            var file: File? = null
            if (keep && dir != null && most > 0) {
                file = File(dir, "live-${number++}.ts")
                try { file.outputStream().use { it.write(old.data!!, 0, old.size) } } catch (e: IOException) { file.delete(); file = null }
            }
            synchronized(lock) {
                if (closed) { file?.delete(); return }
                if (file == null) while (pieces.first() !== old) drop() // nothing may be missing from the middle
                spare = old.data; old.data = null; old.file = file
                if (file == null) drop()
            }
        }
        synchronized(lock) {
            while (pieces.size > 2 && pieces.first().file != null && pieces.sumOf { if (it.file != null) it.size.toLong() else 0L } > most) drop()
            val first = pieces.firstOrNull()?.at ?: return
            while (marks.size > 1 && marks[1].at <= first) marks.removeFirst()
            while (cuts.isNotEmpty() && cuts.first() <= first) cuts.removeFirst()
            while (tables.size > 1 && tables.higherKey(tables.firstKey())!! <= first) tables.pollFirstEntry()
        }
    }
    private fun drop() { pieces.removeFirst().file?.let { f -> if (open?.first == f) { open!!.second.close(); open = null }; f.delete() } }

    /** The stream was interrupted: what follows is a new recording for the player. */
    fun cut() = synchronized(lock) {
        resting = 0; pat = null; pmt = null; pmtPid = -1
        if (stop > 0 && cuts.lastOrNull() != stop) cuts.addLast(stop)
        lock.notifyAll()
    }
    /** Lets go of everything; readers get no more. */
    fun close() = synchronized(lock) { closed = true; while (pieces.isNotEmpty()) drop(); spare = null; marks.clear(); lock.notifyAll() }

    fun timeAt(offset: Long): Long = synchronized(lock) { (marks.lastOrNull { it.at <= offset } ?: marks.firstOrNull())?.time ?: 0 }
    /** The next interruption, or -1. */
    fun cutAfter(offset: Long): Long = synchronized(lock) { cuts.firstOrNull { it > offset } ?: -1 }
    /** Where to start reading for that time: a key frame if they are marked. */
    fun startAt(time: Long): Long = synchronized(lock) {
        val first = pieces.firstOrNull()?.at ?: return stop
        val plain = marks.lastOrNull { it.time <= time } ?: marks.first()
        val key = marks.lastOrNull { it.key && it.time <= time && it.at >= first && plain.time - it.time <= 12000 }
            ?: marks.firstOrNull { it.key && it.time > time && it.time - time < 5000 && it.at >= first }
        maxOf(first, key?.at ?: plain.at)
    }
    /** The programme tables that a player needs before it understands anything after this offset. */
    fun tables(offset: Long): ByteArray = synchronized(lock) {
        val e = tables.floorEntry(offset) ?: return ByteArray(0)
        if (cuts.any { e.key < it && it <= offset }) ByteArray(0) else e.value // those from before an interruption may be wrong
    }

    /** Bytes read, or -1 at the first cut after [start] and once closed. Waits for new data; an interrupt ends that. */
    fun read(offset: Long, to: ByteArray, at: Int, size: Int, start: Long): Int = synchronized(lock) {
        val until: Long
        while (true) {
            if (closed) return -1
            val cut = cuts.firstOrNull { it > start }
            if (cut != null && offset >= cut) return -1
            if (offset < stop) { until = cut ?: stop; break }
            lock.wait()
        }
        if (offset < pieces.first().at) throw Gone()
        var low = 0; var high = pieces.size - 1
        while (low < high) { val mid = (low + high + 1) / 2; if (pieces[mid].at <= offset) low = mid else high = mid - 1 }
        val p = pieces[low]; val inside = (offset - p.at).toInt()
        val n = minOf(size.toLong(), (p.size - inside).toLong(), until - offset).toInt()
        val d = p.data
        if (d != null) { System.arraycopy(d, inside, to, at, n); return n }
        val f = p.file!!
        if (open?.first != f) { open?.second?.close(); open = null; open = f to RandomAccessFile(f, "r") }
        open!!.second.run { seek(inside.toLong()); return read(to, at, n) }
    }

    companion object {
        const val PACKET = 188
        const val PIECE = PACKET * 5577 // a megabyte
        private const val SYNC: Byte = 0x47
        /** Whether this is the beginning of a transport stream. */
        fun fits(b: ByteArray, n: Int) = (0 until PACKET).any { i -> i + 2 * PACKET < n && (0..2).all { b[i + it * PACKET] == SYNC } }
    }
}
