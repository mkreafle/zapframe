package net.shadoworks.zapper.tv

import android.net.Uri
import androidx.annotation.OptIn
import androidx.media3.common.C
import androidx.media3.common.util.UnstableApi
import androidx.media3.datasource.BaseDataSource
import androidx.media3.datasource.DataSpec
import java.io.InterruptedIOException

/** Gives the player a tape from [start] on: first the programme tables, then the stream. */
@OptIn(UnstableApi::class)
class TapeSource(private val tape: Tape, private val start: Long) : BaseDataSource(true) {
    private var head = ByteArray(0); private var at = 0L; private var spec: DataSpec? = null
    override fun open(s: DataSpec): Long { transferInitializing(s); head = tape.tables(start); at = s.position; spec = s; transferStarted(s); return C.LENGTH_UNSET.toLong() }
    override fun read(to: ByteArray, offset: Int, length: Int): Int {
        if (length == 0) return 0
        if (at < head.size) { val n = minOf(length, head.size - at.toInt()); System.arraycopy(head, at.toInt(), to, offset, n); at += n; return n }
        val n = try { tape.read(start + at - head.size, to, offset, length, start) } catch (_: InterruptedException) { Thread.currentThread().interrupt(); throw InterruptedIOException() }
        if (n < 0) return C.RESULT_END_OF_INPUT
        at += n; bytesTransferred(n); return n
    }
    override fun getUri(): Uri? = if (spec == null) null else Uri.parse("tape://live")
    override fun close() { if (spec != null) { spec = null; transferEnded() } }
}
