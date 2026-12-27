package net.shadoworks.zapper.tv

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.http.HttpResponseCache
import android.os.Handler
import android.os.Looper
import android.util.LruCache
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import java.util.concurrent.LinkedBlockingDeque
import java.util.concurrent.ThreadPoolExecutor
import java.util.concurrent.TimeUnit

/** Channel logos, fetched as they come into view and kept small. */
class Logos(context: Context, private val arrived: () -> Unit) {
    private val main = Handler(Looper.getMainLooper())
    private val have = object : LruCache<String, Bitmap>(12 shl 20) { override fun sizeOf(key: String, value: Bitmap) = value.byteCount }
    private val asked = HashSet<String>()
    private val failed = HashMap<String, Int>()
    // The newest request goes first, so that what is on screen now doesn't wait for what has scrolled past.
    private val queue = object : LinkedBlockingDeque<Runnable>() { override fun offer(e: Runnable) = offerFirst(e) }
    private val pool = ThreadPoolExecutor(3, 3, 20, TimeUnit.SECONDS, queue).apply { allowCoreThreadTimeOut(true) }
    init { runCatching { HttpResponseCache.install(File(context.cacheDir, "logos"), 20L shl 20) } }

    operator fun get(url: String): Bitmap? {
        if (url.isEmpty()) return null
        have[url]?.let { return it }
        if (asked.add(url)) pool.execute {
            val b = runCatching { fetch(url) }.getOrNull()
            main.post {
                if (b != null) { have.put(url, b); asked.remove(url); failed.remove(url); arrived() }
                else { // some servers miss one now and then, so ask again later; the number is shown meanwhile
                    val n = (failed[url] ?: 0) + 1; failed[url] = n
                    if (n < 5) main.postDelayed({ asked.remove(url); arrived() }, 10000L shl n)
                }
            }
        }
        return null
    }
    private fun fetch(url: String): Bitmap? {
        var at = URL(url); var c: HttpURLConnection; var hops = 0
        while (true) { // Android doesn't follow redirects from http to https by itself
            c = at.openConnection() as HttpURLConnection
            c.connectTimeout = 8000; c.readTimeout = 15000; c.instanceFollowRedirects = false
            if (c.responseCode !in 300..399 || ++hops > 5) break
            at = URL(at, c.getHeaderField("Location") ?: return null)
        }
        val data = c.inputStream.use { i -> val b = i.readBytes(); if (b.size > 8 shl 20) return null; b }
        val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeByteArray(data, 0, data.size, o)
        var by = 1
        while (maxOf(o.outWidth, o.outHeight) / (by * 2) >= 200) by *= 2
        val b = BitmapFactory.decodeByteArray(data, 0, data.size, BitmapFactory.Options().apply { inSampleSize = by }) ?: return null
        val most = maxOf(b.width, b.height)
        return if (most <= 220) b else Bitmap.createScaledBitmap(b, maxOf(1, b.width * 200 / most), maxOf(1, b.height * 200 / most), true)
    }
}
