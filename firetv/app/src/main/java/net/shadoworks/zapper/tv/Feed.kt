package net.shadoworks.zapper.tv

import java.io.IOException
import java.io.InterruptedIOException
import java.net.HttpURLConnection
import java.net.URL

/** Fetches a live channel into a tape on a thread of its own, and connects again by itself for as long as it is open. */
class Feed(private val tape: Tape, private val url: String, private val agent: String, private val referrer: String, private val heard: (Event) -> Unit) {
    sealed class Event {
        object Flowing : Event() // the first data of a connection has arrived
        class Lost(val attempt: Int, val tunerError: String) : Event() // it tries again
        class Failed(val tunerError: String) : Event() // it doesn't any more
        object Unsuitable : Event() // reachable, but not something for a tape
    }
    @Volatile private var stopped = false
    @Volatile private var connection: HttpURLConnection? = null
    @Volatile var arrived = 0L; private set // when the last data came, in ms
    private var had = false; private var answered = false
    private val thread = Thread(::run, "feed").apply { isDaemon = true; start() }

    fun stop() {
        stopped = true; tape.close(); thread.interrupt()
        connection?.let { c -> Thread { runCatching { c.disconnect() } }.start() } // this can take a moment
    }
    private fun say(e: Event) { if (!stopped) heard(e) }

    private fun run() {
        var attempt = 0; var answers = 0
        while (!stopped) {
            val began = System.currentTimeMillis(); var error = ""; answered = false
            try { if (!fetch()) return say(Event.Unsuitable) } catch (e: Refused) { error = e.message ?: "" } catch (_: IOException) {} catch (_: RuntimeException) {}
            finally { runCatching { connection?.disconnect() }; connection = null }
            if (stopped) return
            tape.cut()
            if (arrived - began > 15000) attempt = 0
            if (answered) answers++
            // A server that never sends this format may still have the other one. One that can't be reached says nothing about that.
            if (++attempt > TRIES || (!had && answers >= 3 && error.isEmpty())) return say(if (had || attempt > TRIES) Event.Failed(error) else Event.Unsuitable)
            say(Event.Lost(attempt, error))
            try { Thread.sleep(minOf(500L shl (attempt - 1), 8000L)) } catch (_: InterruptedException) { return }
        }
    }
    private class Refused(header: String) : IOException(header)

    private fun open(address: String, hops: Int = 5): HttpURLConnection {
        val c = URL(address).openConnection() as HttpURLConnection
        connection = c
        c.connectTimeout = 10000; c.readTimeout = if (had) 20000 else 40000 // some servers only start encoding when a channel is opened
        c.instanceFollowRedirects = false; c.setRequestProperty("User-Agent", agent); c.setRequestProperty("Accept-Encoding", "identity")
        if (referrer.isNotEmpty()) c.setRequestProperty("Referer", referrer)
        val code = c.responseCode; answered = true
        if (code in 300..399 && hops > 0) {
            val next = c.getHeaderField("Location")?.let { URL(URL(address), it) }; c.disconnect()
            if (next != null && next.protocol in listOf("http", "https")) return open(next.toString(), hops - 1)
        }
        if (code !in 200..299) throw Refused(c.getHeaderField("X-HDHomeRun-Error") ?: "")
        return c
    }
    /** False if it isn't a transport stream. */
    private fun fetch(): Boolean {
        val input = open(url).inputStream; val b = ByteArray(1 shl 16); var n = 0
        while (n < 4 * Tape.PACKET) { val r = input.read(b, n, b.size - n); if (r < 0) break; n += r }
        if (n == 0) throw InterruptedIOException()
        if (!Tape.fits(b, n)) return false
        var first = true
        while (n >= 0 && !stopped) {
            if (n > 0) { arrived = System.currentTimeMillis(); tape.append(b, n, arrived); had = true; if (first) { first = false; say(Event.Flowing) } }
            n = input.read(b)
        }
        return true
    }
    private companion object { const val TRIES = 8 }
}
