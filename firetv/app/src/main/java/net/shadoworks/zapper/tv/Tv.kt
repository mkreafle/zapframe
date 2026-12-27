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
import androidx.media3.exoplayer.video.VideoFrameMetadataListener
import androidx.media3.ui.AspectRatioFrameLayout
import androidx.media3.ui.PlayerView
import java.util.Locale
import kotlin.math.abs

/** Plays one live channel and keeps at it, with the same patience as Zapper on Linux. */
@OptIn(UnstableApi::class)
class Tv(private val activity: Activity, private val view: PlayerView) : Player.Listener, AnalyticsListener {
    enum class State { STOPPED, LOADING, BUFFERING, PLAYING, RECONNECTING, FAILED }
    class Track(val name: String, val selected: Boolean, val pick: () -> Unit)

    var changed: () -> Unit = {}
    var state = State.STOPPED; private set
    var attempt = 0; private set
    var reason = ""; private set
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
        attempt = 0; asked = now(); reason = ""; showRate(0f); load()
    }
    fun retry() { attempt = 0; asked = now(); reason = ""; load() }
    /** Lets go of the stream, and with it the tuner and the memory. */
    fun stop() {
        main.removeCallbacksAndMessages(null)
        player?.let {
            // Closing can time out and report that as an error, which must not look like a lost stream.
            it.removeListener(this); it.removeAnalyticsListener(this); it.clearVideoFrameMetadataListener(measurer)
            it.stop(); it.release()
        }
        player = null; view.player = null; showRate(0f); set(State.STOPPED)
    }

    private fun load() {
        main.removeCallbacksAndMessages(null)
        if (url.isEmpty()) return
        val p = player ?: make()
        waitingSince = now(); playingSince = 0; frames = 0; rate = 0f; dropped = 0
        // After two plain retries, every other attempt tries the other container format.
        val address = if (attempt >= 3 && attempt % 2 == 1 && other.isNotEmpty() && other != url) other else url
        val http = DefaultHttpDataSource.Factory().setAllowCrossProtocolRedirects(true).setConnectTimeoutMs(10000)
            .setReadTimeoutMs(40000) // some servers only start encoding when a channel is opened
            .setUserAgent(agent.ifEmpty { "Zapper TV/${BuildInfo.VERSION}" })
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
        main.removeCallbacksAndMessages(null)
        player?.stop()
        if (++attempt > 8) { set(State.FAILED); return }
        set(State.RECONNECTING)
        main.postDelayed(::load, minOf(500L shl (attempt - 1), 8000L))
    }
    private fun watchdog() {
        val moving = state == State.PLAYING
        if (moving && playingSince > 0 && now() - playingSince > 15000) attempt = 0
        if (!moving && now() - waitingSince > if (attempt == 0 && playingSince == 0L) 45000 else 20000) return lost()
        main.postDelayed(::watchdog, 1000)
    }

    override fun onPlaybackStateChanged(playbackState: Int) {
        when (playbackState) {
            Player.STATE_READY -> { reason = ""; if (playingSince == 0L) { playingSince = now(); log("playing after ${now() - asked} ms") }; set(State.PLAYING) }
            Player.STATE_BUFFERING -> if (state == State.PLAYING) { waitingSince = now(); log("buffering"); set(State.BUFFERING) }
            Player.STATE_ENDED -> lost()
        }
    }
    override fun onPlayWhenReadyChanged(play: Boolean, why: Int) { // another app took the sound for good: a paused live stream is of no use
        if (!play && why == Player.PLAY_WHEN_READY_CHANGE_REASON_AUDIO_FOCUS_LOSS) main.post(::stop)
    }
    override fun onPlayerError(error: PlaybackException) {
        log("error ${error.errorCodeName}")
        val answer = generateSequence<Throwable>(error) { it.cause }.filterIsInstance<HttpDataSource.InvalidResponseCodeException>().firstOrNull()
        answer?.headerFields?.entries?.firstOrNull { "X-HDHomeRun-Error".equals(it.key, true) }?.value?.firstOrNull()?.let { reason = Hdhr.problem(it, tuners) }
        lost()
    }
    override fun onDroppedVideoFrames(e: AnalyticsListener.EventTime, n: Int, ms: Long) { dropped += n; log("dropped $n, $dropped in all") }
    override fun onVideoDecoderInitialized(e: AnalyticsListener.EventTime, name: String, at: Long, ms: Long) { decoder = name; log("video decoder $name") }
    override fun onAudioDecoderInitialized(e: AnalyticsListener.EventTime, name: String, at: Long, ms: Long) = log("sound decoder $name")
    private var decoder = ""
    private fun log(s: String) { Log.i("Zapper", s) } // never addresses: they hold the login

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
            a?.sampleMimeType?.substringAfter('/')?.uppercase()?.replace("MP4A-LATM", "AAC") ?: "").filter { it.isNotEmpty() }.joinToString(" · ")
    }
}
