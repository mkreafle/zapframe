package net.shadoworks.zapper.tv

import android.app.Activity
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import android.view.WindowManager
import androidx.annotation.OptIn
import androidx.media3.common.AudioAttributes
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.PlaybackException
import androidx.media3.common.Player
import androidx.media3.common.TrackSelectionOverride
import androidx.media3.common.util.UnstableApi
import androidx.media3.datasource.DefaultHttpDataSource
import androidx.media3.datasource.HttpDataSource
import androidx.media3.exoplayer.DefaultLoadControl
import androidx.media3.exoplayer.DefaultRenderersFactory
import androidx.media3.exoplayer.ExoPlayer
import androidx.media3.exoplayer.analytics.AnalyticsListener
import androidx.media3.exoplayer.source.DefaultMediaSourceFactory
import androidx.media3.exoplayer.source.ProgressiveMediaSource
import androidx.media3.exoplayer.upstream.DefaultLoadErrorHandlingPolicy
import androidx.media3.extractor.DefaultExtractorsFactory
import androidx.media3.exoplayer.video.VideoFrameMetadataListener
import androidx.media3.ui.AspectRatioFrameLayout
import androidx.media3.ui.PlayerView
import java.io.File
import java.util.Locale
import kotlin.math.abs

/** Plays one live channel, or a recording, and keeps at it with the same patience as Zapframe on Linux. */
@OptIn(UnstableApi::class)
class Tv(private val activity: Activity, private val view: PlayerView) : Player.Listener, AnalyticsListener {
    enum class State { STOPPED, LOADING, BUFFERING, PLAYING, RECONNECTING, FAILED }
    class Track(val name: String, val selected: Boolean, val pick: () -> Unit)

    var changed: () -> Unit = {}
    var state = State.STOPPED; private set
    var attempt = 0; private set
    var reason = ""; private set
    var paused = false; private set
    var ended: () -> Unit = {} // a recording was played to its end
    var tuners = 0
    var matchFilm = false; set(v) { field = v; if (!v) showRate(0f) }
    var picture = 0; set(v) {
        field = v
        view.resizeMode = listOf(AspectRatioFrameLayout.RESIZE_MODE_FIT, AspectRatioFrameLayout.RESIZE_MODE_ZOOM, AspectRatioFrameLayout.RESIZE_MODE_FILL)[v]
    }
    private val main = Handler(Looper.getMainLooper())
    private var player: ExoPlayer? = null
    private var url = ""; private var other = ""; private var agent = ""; private var referrer = ""
    private var waitingSince = 0L; private var playingSince = 0L; private var asked = 0L
    @Volatile private var frames = 0; private var lastFrameUs = 0L; private var rate = 0f; private var dropped = 0
    val active get() = state != State.STOPPED && state != State.FAILED

    // ---- the tape: the live stream goes through it, so that it can be paused and played again

    enum class Rewind { MEMORY, PAUSED, ALWAYS } // when older parts go to the storage
    var rewind = Rewind.PAUSED
    private var tape: Tape? = null; private var feed: Feed? = null
    private var opened = 0L // where on the tape the player began
    private var atLive = true; private var dry = false // it has played all there is
    private var goal = -1L // of a jump that is being chosen, in ms
    private var file = ""; private var key = ""; private var fileAt = 0L; private var growing = false; private var length = 0L

    val recorded get() = file.isNotEmpty()
    val rewindable get() = active && (recorded || (tape?.end ?: 0) > 0)
    /** In ms: on the clock for live TV, from the start for a recording. */
    val place: Long get() {
        if (goal >= 0) return goal
        if (recorded) return fileAt
        val t = tape ?: return 0
        return (t.timeAt(opened) + (player?.currentPosition ?: 0)).coerceIn(t.beginTime, maxOf(t.beginTime, t.endTime))
    }
    val oldest get() = if (recorded) 0 else tape?.beginTime ?: 0
    val newest get() = if (recorded) maxOf(length, fileAt) else tape?.endTime ?: 0
    val live get() = !recorded && atLive && !paused && goal < 0
    val stillGrowing get() = growing

    fun pause(on: Boolean) {
        if (on == paused || (on && !rewindable)) return
        paused = on
        if (on) { atLive = false; if (rewind != Rewind.MEMORY) tape?.keep = true }
        waitingSince = now(); player?.playWhenReady = !on; changed()
    }
    /** Several jumps in a row become one. */
    fun jump(ms: Long) {
        if (!rewindable) return
        val to = place + ms
        if (!recorded && ms > 0 && to > newest - LIVE) return goLive()
        goal = if (recorded) to.coerceIn(0, maxOf(0, newest - 3000)) else maxOf(oldest, to)
        if (!recorded) { atLive = false; if (rewind != Rewind.MEMORY) tape?.keep = true }
        main.removeCallbacks(land); main.postDelayed(land, 350); changed()
    }
    private val land = Runnable {
        val to = goal; if (to < 0) return@Runnable
        waitingSince = now()
        if (recorded) { fileAt = to; goal = -1; player?.seekTo(to) } else tape?.let { openAt(it.startAt(to), false) }
        changed()
    }
    fun goLive() {
        val t = tape ?: return
        if (recorded || !active || live) return
        paused = false
        openAt(maxOf(t.startAt(t.endTime - 1500), t.begin), true); changed()
    }
    fun growing(on: Boolean) { growing = on }

    private fun openAt(offset: Long, liveNow: Boolean) {
        val t = tape ?: return; val p = player ?: make()
        main.removeCallbacks(land)
        opened = offset; atLive = liveNow; goal = -1; dry = false; waitingSince = now(); playingSince = 0; frames = 0
        p.stop(); p.setMediaSource(progressive { TapeSource(t, offset) }); p.prepare(); p.playWhenReady = !paused
        if (state != State.RECONNECTING) set(if (state == State.PLAYING || state == State.BUFFERING) State.BUFFERING else State.LOADING)
    }
    private fun progressive(from: androidx.media3.datasource.DataSource.Factory) = ProgressiveMediaSource.Factory(from, DefaultExtractorsFactory().setTsExtractorTimestampSearchBytes(1800 * 188))
        .setLoadErrorHandlingPolicy(DefaultLoadErrorHandlingPolicy(0)).createMediaSource(MediaItem.fromUri(if (recorded) file else "tape://live"))
    /** What is left when the app was killed: up to 3 GB, so it goes as soon as the app is opened again. */
    init {
        File(activity.cacheDir, "live").let { it.renameTo(File(it.path + "-" + System.currentTimeMillis())) } // out of the way of a new tape
        Thread { activity.cacheDir.listFiles { f -> f.name.startsWith("live-") }?.forEach { it.deleteRecursively() } }.start()
    }
    private fun startTape() {
        val limit = (Runtime.getRuntime().maxMemory() / 5).coerceIn(24L shl 20, 96L shl 20)
        val dir = if (rewind == Rewind.MEMORY) null else File(activity.cacheDir, "live")
        val room = if (dir == null) 0 else activity.cacheDir.usableSpace - (700L shl 20) // the system needs some too
        val t = Tape(limit, dir, room.coerceIn(0, 3L shl 30)); t.keep = rewind == Rewind.ALWAYS
        tape = t; attempt = 0
        feed = Feed(t, url, agent.ifEmpty { AGENT }, referrer) { e -> main.post { if (tape === t) heard(e) } }
        set(State.LOADING); openAt(0, true)
    }
    private fun dropTape() { feed?.stop(); feed = null; tape = null; goal = -1; atLive = true; dry = false }
    private fun heard(e: Feed.Event) {
        when (e) {
            is Feed.Event.Flowing -> { reason = ""; if (dry) goOn() }
            is Feed.Event.Lost -> { log("stream lost, try ${e.attempt}"); if (e.tunerError.isNotEmpty()) reason = Hdhr.problem(e.tunerError, tuners); if (dry || playingSince == 0L) { attempt = e.attempt; set(State.RECONNECTING) } }
            is Feed.Event.Failed -> { feedDead = true; if (e.tunerError.isNotEmpty()) reason = Hdhr.problem(e.tunerError, tuners); if (dry || playingSince == 0L) fail() }
            is Feed.Event.Unsuitable -> { log("not for the tape"); dropTape(); direct = true; attempt = 0; load() }
        }
    }
    private var feedDead = false; private var direct = false
    private fun fail() { player?.stop(); main.removeCallbacksAndMessages(null); dropTape(); set(State.FAILED) }
    /** The player is at an interruption. It goes on after that, as soon as there is something. */
    private fun goOn() {
        val t = tape ?: return; val next = t.cutAfter(opened)
        if (next >= 0 && t.end > next) openAt(next, atLive)
        else if (feedDead) fail()
        else { dry = true; set(State.RECONNECTING) }
    }

    fun playFile(url: String, token: String, from: Long, isGrowing: Boolean) {
        dropTape(); main.removeCallbacksAndMessages(null)
        file = url; key = token; fileAt = from; growing = isGrowing; length = 0; paused = false
        attempt = 0; asked = now(); reason = ""; showRate(0f); load()
    }
    private fun loadFile() {
        val p = player ?: make()
        val http = DefaultHttpDataSource.Factory().setConnectTimeoutMs(10000).setReadTimeoutMs(15000).setUserAgent(AGENT).setDefaultRequestProperties(mapOf("Authorization" to "Bearer $key"))
        p.stop(); p.setMediaSource(progressive(http), fileAt); p.prepare(); p.playWhenReady = !paused
        set(if (attempt > 0) State.RECONNECTING else State.LOADING)
        main.postDelayed(::watchdog, 1000)
    }

    private fun now() = SystemClock.elapsedRealtime()
    private fun set(s: State) {
        state = s
        // The stick's own screen saver takes over whenever there is no moving picture.
        if (s == State.PLAYING || s == State.LOADING || s == State.BUFFERING) activity.window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        else activity.window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        changed()
    }

    fun play(url: String, other: String, agent: String, referrer: String) {
        this.url = url; this.other = other; this.agent = agent; this.referrer = referrer
        file = ""; direct = !url.startsWith("http", true) || url.substringBefore('?').endsWith(".m3u8", true)
        dropTape(); paused = false; attempt = 0; asked = now(); reason = ""; showRate(0f); load()
    }
    fun retry() { dropTape(); paused = false; attempt = 0; asked = now(); reason = ""; load() }
    /** Lets go of the stream, and with it the tuner and the memory. */
    fun stop() {
        main.removeCallbacksAndMessages(null); dropTape(); paused = false; file = ""
        player?.let {
            // Closing can time out and report that as an error, which must not look like a lost stream.
            it.removeListener(this); it.removeAnalyticsListener(this); it.clearVideoFrameMetadataListener(measurer)
            it.stop(); it.release()
        }
        player = null; view.player = null; showRate(0f); set(State.STOPPED)
    }

    private fun load() {
        main.removeCallbacksAndMessages(null)
        waitingSince = now(); playingSince = 0; frames = 0; rate = 0f; dropped = 0
        if (recorded) return loadFile()
        if (url.isEmpty()) return
        if (!direct) { feedDead = false; startTape(); main.postDelayed(::watchdog, 1000); return }
        val p = player ?: make()
        // After two plain retries, every other attempt tries the other container format.
        val address = if (attempt >= 3 && attempt % 2 == 1 && other.isNotEmpty() && other != url) other else url
        val http = DefaultHttpDataSource.Factory().setAllowCrossProtocolRedirects(true).setConnectTimeoutMs(10000)
            .setReadTimeoutMs(40000) // some servers only start encoding when a channel is opened
            .setUserAgent(agent.ifEmpty { AGENT })
            .apply { if (referrer.isNotEmpty()) setDefaultRequestProperties(mapOf("Referer" to referrer)) }
        val item = MediaItem.fromUri(address)
        val source = if (address.startsWith("rtsp", true)) DefaultMediaSourceFactory(activity).createMediaSource(item)
            else DefaultMediaSourceFactory(androidx.media3.datasource.DefaultDataSource.Factory(activity, http)).createMediaSource(item)
        p.stop(); p.setMediaSource(source); p.prepare(); p.playWhenReady = true
        set(if (attempt > 0) State.RECONNECTING else State.LOADING)
        main.postDelayed(::watchdog, 1000)
    }
    private fun make() = ExoPlayer.Builder(activity,
        DefaultRenderersFactory(activity).setExtensionRendererMode(DefaultRenderersFactory.EXTENSION_RENDERER_MODE_ON).setEnableDecoderFallback(true))
        .setLoadControl(DefaultLoadControl.Builder().setBufferDurationsMs(8000, 20000, 1000, 2500).setTargetBufferBytes(24 shl 20).build()) // sticks have 1 GB of memory
        .setReleaseTimeoutMs(2000).setDetachSurfaceTimeoutMs(4000)
        .setAudioAttributes(AudioAttributes.Builder().setUsage(C.USAGE_MEDIA).setContentType(C.AUDIO_CONTENT_TYPE_MOVIE).build(), true)
        .build().also {
            player = it; view.player = it; it.addListener(this); it.addAnalyticsListener(this)
            it.trackSelectionParameters = it.trackSelectionParameters.buildUpon().setTrackTypeDisabled(C.TRACK_TYPE_TEXT, true).build()
            it.setVideoFrameMetadataListener(measurer)
        }

    private fun lost() {
        if (player == null) return
        main.removeCallbacks(land); main.removeCallbacks(again)
        player?.stop()
        if (++attempt > if (recorded) 3 else 8) return fail()
        set(State.RECONNECTING)
        main.postDelayed(again, minOf(500L shl (attempt - 1), 8000L))
    }
    private val again = Runnable { // the connection is fine as long as the tape is; then only the player begins again
        val t = tape
        if (t == null) load() else if (t.end > 0) openAt(if (opened < t.begin) t.startAt(t.beginTime + 1000) else t.startAt(place), atLive) else openAt(0, true)
    }
    private fun watchdog() {
        val moving = state == State.PLAYING
        if (recorded && moving && goal < 0) player?.let { fileAt = it.currentPosition; if (it.duration > 0) length = it.duration }
        if (paused || dry) waitingSince = now()
        val quiet = feed.let { it != null && playingSince == 0L && it.arrived == 0L } // the tape's connection has its own patience
        if (quiet) waitingSince = now()
        if (tape != null || recorded) changed() // the newest part moves on
        if (moving && playingSince > 0 && now() - playingSince > 15000) attempt = 0
        if (!moving && now() - waitingSince > if (attempt == 0 && playingSince == 0L) 45000 else 20000) return lost()
        main.postDelayed(::watchdog, 1000)
    }

    override fun onPlaybackStateChanged(playbackState: Int) {
        when (playbackState) {
            Player.STATE_READY -> { reason = ""; if (playingSince == 0L) { playingSince = now(); log("playing after ${now() - asked} ms") }; set(State.PLAYING) }
            Player.STATE_BUFFERING -> if (state == State.PLAYING) { waitingSince = now(); log("buffering"); set(State.BUFFERING) }
            Player.STATE_ENDED -> if (tape != null) goOn() else if (recorded) fileOver() else lost()
        }
    }
    private fun fileOver() {
        val at = player?.currentPosition ?: fileAt; val more = growing && at > length - 60000
        if (more) { fileAt = maxOf(0, at - 500); waitingSince = now(); set(State.BUFFERING); main.postDelayed({ if (recorded && active) loadFile() }, 4000) } // there will be more by then
        else { val f = ended; f() }
    }
    override fun onPlayWhenReadyChanged(play: Boolean, why: Int) { // another app took the sound for good: a paused live stream is of no use
        if (!play && why == Player.PLAY_WHEN_READY_CHANGE_REASON_AUDIO_FOCUS_LOSS) main.post { if (rewindable) pause(true) else stop() }
    }
    override fun onPlayerError(error: PlaybackException) {
        log("error ${error.errorCodeName}")
        val answer = generateSequence<Throwable>(error) { it.cause }.filterIsInstance<HttpDataSource.InvalidResponseCodeException>().firstOrNull()
        answer?.headerFields?.entries?.firstOrNull { "X-HDHomeRun-Error".equals(it.key, true) }?.value?.firstOrNull()?.let { reason = Hdhr.problem(it, tuners) }
        val gone = generateSequence<Throwable>(error) { it.cause }.any { it is Tape.Gone }
        if (gone && tape != null) { val t = tape!!; openAt(t.startAt(t.beginTime + 1000), false) } // the tape ran out under it
        else lost()
    }
    override fun onDroppedVideoFrames(e: AnalyticsListener.EventTime, n: Int, ms: Long) { dropped += n; log("dropped $n, $dropped in all") }
    override fun onVideoDecoderInitialized(e: AnalyticsListener.EventTime, name: String, at: Long, ms: Long) { decoder = name; log("video decoder $name") }
    override fun onAudioDecoderInitialized(e: AnalyticsListener.EventTime, name: String, at: Long, ms: Long) = log("sound decoder $name")
    private var decoder = ""
    private fun log(s: String) { Log.i("Zapframe", s) } // never addresses: they hold the login

    // ---- frame rate

    private val measurer = VideoFrameMetadataListener { us, _, _, _ -> measure(us) }
    private val gaps = LongArray(48)
    private fun measure(us: Long) { // on the playback thread
        if (frames < 0) return
        val gap = us - lastFrameUs; lastFrameUs = us
        if (gap !in 5000..100000) return // a new stream or a jump
        gaps[frames++] = gap
        if (frames < gaps.size) return
        frames = -1
        val fps = 1e6f / gaps.sortedArray()[gaps.size / 2] // the usual gap, whatever happened at the start
        main.post { rate = fps; log("%.2f frames a second".format(Locale.US, fps)); if (matchFilm && fps in 23.5f..24.5f) showRate(fps); changed() }
    }
    /** Whether the system lets apps choose film's rate. Fire OS may hide it until its own setting is on. */
    val filmModes get() = activity.window.windowManager.defaultDisplay.supportedModes.any { it.refreshRate in 23.5f..24.5f }
    /** Asks the TV for film's own rate; 0 goes back to the usual one. */
    private fun showRate(fps: Float) {
        val w = activity.window; val display = w.windowManager.defaultDisplay; val mode = display.mode
        val want = if (fps == 0f) 0 else display.supportedModes.filter { it.physicalWidth == mode.physicalWidth && it.physicalHeight == mode.physicalHeight }
            .minByOrNull { abs(it.refreshRate - fps) }?.takeIf { abs(it.refreshRate - fps) < 0.6f }?.modeId ?: 0
        if (w.attributes.preferredDisplayModeId != want) { w.attributes = w.attributes.apply { preferredDisplayModeId = want }; log("display mode $want") }
    }

    // ---- tracks

    fun tracks(type: Int): List<Track> {
        val p = player ?: return emptyList()
        return p.currentTracks.groups.filter { it.type == type }.flatMap { g -> (0 until g.length).filter { g.isTrackSupported(it) }.map { i -> g to i } }.mapIndexed { n, (g, i) ->
            val f = g.getTrackFormat(i)
            val language = f.language?.takeIf { it != "und" }?.let { Locale.forLanguageTag(it).displayLanguage }
            val name = listOfNotNull(f.label ?: language ?: "Track ${n + 1}", if (type == C.TRACK_TYPE_AUDIO && f.channelCount > 2) "5.1" else null).joinToString(" · ")
            Track(name, g.isTrackSelected(i)) {
                p.trackSelectionParameters = p.trackSelectionParameters.buildUpon().setTrackTypeDisabled(type, false).setOverrideForType(TrackSelectionOverride(g.mediaTrackGroup, i)).build()
            }
        }
    }
    fun off(type: Int) { player?.let { it.trackSelectionParameters = it.trackSelectionParameters.buildUpon().setTrackTypeDisabled(type, true).build() } }
    override fun onTracksChanged(tracks: androidx.media3.common.Tracks) = changed()

    val info: String get() {
        val v = player?.videoFormat ?: return ""; val a = player?.audioFormat
        return listOf("${v.width}×${v.height}", v.sampleMimeType?.substringAfter('/')?.uppercase()?.replace("AVC", "H.264") ?: "",
            if (rate > 0) "%.0f fps".format(rate) else "", if (decoder.startsWith("OMX.google") || decoder.startsWith("c2.android")) "software" else "hardware",
            if (tape == null && !recorded) "can't rewind" else "", a?.sampleMimeType?.substringAfter('/')?.uppercase()?.replace("MP4A-LATM", "AAC") ?: "").filter { it.isNotEmpty() }.joinToString(" · ")
    }

    private companion object { const val LIVE = 4000L; const val AGENT = "Zapframe TV/${BuildInfo.VERSION}" }
}
