package net.shadoworks.zapper.tv

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.os.Build
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import android.text.TextUtils
import android.util.LruCache

/** Material 3 dark, the same tones as Zapframe on Linux. */
object Theme {
    private fun c(rgb: Long) = (0xff000000 or rgb).toInt()
    val surface = c(0x111418); val low = c(0x191c20); val container = c(0x1d2024); val high = c(0x272a2f)
    val text = c(0xe1e2e8); val dim = c(0xc3c7cf); val outline = c(0x42474e); val faint = c(0x7c828b); val primary = c(0xa0cafd); val ink = c(0x003258)
    val secondary = c(0x3b4858); val secondaryInk = c(0xd6e3f7); val error = c(0xffb4ab); val recording = c(0xff5a4f); val advert = c(0xe6c36a)
    const val FLOAT = 0xf21d2024.toInt()

    private lateinit var regular: Typeface
    private lateinit var medium: Typeface
    fun load(context: Context) {
        fun face(weight: Int): Typeface = if (Build.VERSION.SDK_INT >= 26)
            Typeface.Builder(context.assets, "GoogleSansFlex.ttf").setFontVariationSettings("'wght' $weight").build() ?: Typeface.DEFAULT
        else Typeface.createFromAsset(context.assets, "GoogleSansFlex.ttf")
        regular = face(400); medium = face(500)
    }
    fun face(bold: Boolean) = if (bold) medium else regular
}

/** Draws on a 1280x720 page, whatever the size of the screen. */
class Pen {
    lateinit var canvas: Canvas
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val line = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
    private val picture = Paint(Paint.FILTER_BITMAP_FLAG or Paint.ANTI_ALIAS_FLAG)
    private val paints = HashMap<Int, TextPaint>()
    private val cut = LruCache<String, String>(600)
    private val blocks = LruCache<String, StaticLayout>(40)
    private val box = RectF()

    private fun paint(size: Float, bold: Boolean) = paints.getOrPut(size.toInt() * 2 + if (bold) 1 else 0) {
        TextPaint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG).apply { textSize = size; typeface = Theme.face(bold) }
    }
    fun box(x: Float, y: Float, w: Float, h: Float, r: Float, color: Int, border: Boolean = false) {
        box.set(x, y, x + w, y + h)
        if (color != 0) { fill.color = color; canvas.drawRoundRect(box, r, r, fill) }
        if (border) { line.color = Theme.primary; line.strokeWidth = 3f; box.inset(1.5f, 1.5f); canvas.drawRoundRect(box, r - 1.5f, r - 1.5f, line) }
    }
    fun width(s: String, size: Float, bold: Boolean = false) = paint(size, bold).measureText(s)
    /** One line, its middle at [cy], cut off with an ellipsis at [most]. [align]: 0 left, 0.5 centre, 1 right. */
    fun text(s: String, x: Float, cy: Float, size: Float, color: Int, bold: Boolean = false, most: Float = 2000f, align: Float = 0f) {
        if (s.isEmpty() || most <= 0) return
        val p = paint(size, bold)
        val shown = cut["$s\u0000$size$bold${most.toInt()}"] ?: TextUtils.ellipsize(s, p, most, TextUtils.TruncateAt.END).toString().also { cut.put("$s\u0000$size$bold${most.toInt()}", it) }
        p.color = color
        canvas.drawText(shown, if (align == 0f) x else x - p.measureText(shown) * align, cy - (p.ascent() + p.descent()) / 2, p)
    }
    /** Wrapped text from [y] down; returns its height. */
    fun block(s: String, x: Float, y: Float, w: Float, size: Float, color: Int, bold: Boolean = false, lines: Int = 9, centre: Boolean = false): Float {
        if (s.isEmpty()) return 0f
        val b = blocks["$s\u0000$size$bold$w$lines$color"] ?: StaticLayout.Builder.obtain(s, 0, s.length, TextPaint(paint(size, bold)).apply { this.color = color }, w.toInt())
            .setMaxLines(lines).setEllipsize(TextUtils.TruncateAt.END).setLineSpacing(0f, 1.12f)
            .setAlignment(if (centre) Layout.Alignment.ALIGN_CENTER else Layout.Alignment.ALIGN_NORMAL).build().also { blocks.put("$s\u0000$size$bold$w$lines$color", it) }
        canvas.save(); canvas.translate(x, y); b.draw(canvas); canvas.restore()
        return b.height.toFloat()
    }
    /** How tall [block] will be. */
    fun lines(s: String, w: Float, size: Float): Float = if (s.isEmpty()) 0f else StaticLayout.Builder.obtain(s, 0, s.length, paint(size, false), w.toInt()).setMaxLines(9).setLineSpacing(0f, 1.12f).build().height.toFloat()
    fun icon(name: String, cx: Float, cy: Float, size: Float, color: Int) {
        fill.color = color
        canvas.save(); canvas.translate(cx - size / 2, cy + size / 2); canvas.scale(size / 960, size / 960); canvas.drawPath(Icons[name], fill); canvas.restore()
    }
    fun logo(b: android.graphics.Bitmap?, number: String, x: Float, y: Float, w: Float, h: Float) {
        if (b == null) return text(number, x + w / 2, y + h / 2, minOf(h * 0.4f, 30f), Theme.dim, true, w, 0.5f)
        val k = minOf(w / b.width, h / b.height); val bw = b.width * k; val bh = b.height * k
        box.set(x + (w - bw) / 2, y + (h - bh) / 2, x + (w + bw) / 2, y + (h + bh) / 2); canvas.drawBitmap(b, null, box, picture)
    }
    fun bar(x: Float, y: Float, w: Float, part: Float) { box(x, y, w, 4f, 2f, Theme.outline); if (part > 0) box(x, y, w * part, 4f, 2f, Theme.primary) }
    inline fun clip(x: Float, y: Float, w: Float, h: Float, draw: () -> Unit) { canvas.save(); canvas.clipRect(x, y, x + w, y + h); draw(); canvas.restore() }
}
