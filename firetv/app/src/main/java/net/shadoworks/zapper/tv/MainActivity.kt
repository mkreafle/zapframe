package net.shadoworks.zapper.tv

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.content.pm.ApplicationInfo
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.StateListDrawable
import android.os.Bundle
import android.text.InputType
import android.text.method.PasswordTransformationMethod
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.inputmethod.EditorInfo
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import androidx.media3.ui.PlayerView

class MainActivity : Activity(), Ui.Host {
    private lateinit var store: Store
    private lateinit var tv: Tv
    private lateinit var ui: Ui
    private lateinit var root: FrameLayout
    private var form: View? = null
    private var away = false

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        Theme.load(this)
        store = Store(this)
        provision(intent)
        val video = PlayerView(this).apply { useController = false; isFocusable = false; setShutterBackgroundColor(Color.BLACK) }
        tv = Tv(this, video)
        ui = Ui(this, store, tv, this)
        root = FrameLayout(this).apply { setBackgroundColor(Color.BLACK); addView(video, -1, -1); addView(ui, -1, -1) }
        setContentView(root)
        ui.requestFocus(); store.start()
    }
    override fun onNewIntent(intent: Intent) { super.onNewIntent(intent); if (provision(intent)) recreate() }

    /** Test builds take a login from adb, to save typing it with the remote. */
    private fun provision(intent: Intent): Boolean {
        if (applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE == 0) return false
        val given = listOf("server", "user", "pass", "playlist", "source", "reminders", "recorder", "recorderToken").mapNotNull { k -> intent.getStringExtra(k)?.let { k to it } }.toMap()
        if (given.isNotEmpty()) store.provision(given)
        return given.isNotEmpty()
    }

    // Leaving the app lets go of the stream, and with it the tuner.
    override fun onStop() { super.onStop(); ui.away(true); if (tv.state != Tv.State.STOPPED) { away = true; tv.stop() } }
    override fun onStart() { super.onStart(); ui.away(false); if (away) { away = false; ui.resume() } }
    override fun onDestroy() { tv.stop(); super.onDestroy() }
    override fun quit() = finishAndRemoveTask()

    // ---- typing

    private fun px(v: Int) = (v * resources.displayMetrics.widthPixels / 1280f).toInt()
    private fun label(s: String, size: Int, color: Int, bold: Boolean = false) = TextView(this).apply {
        text = s; setTextSize(0, px(size).toFloat()); setTextColor(color); typeface = Theme.face(bold); setLineSpacing(0f, 1.15f)
    }
    private fun plate(on: Int, off: Int) = StateListDrawable().apply {
        fun shape(c: Int, line: Boolean) = GradientDrawable().apply { setColor(c); cornerRadius = px(26).toFloat(); if (line) setStroke(px(3), Theme.primary) }
        addState(intArrayOf(android.R.attr.state_focused), shape(on, true)); addState(intArrayOf(), shape(off, false))
    }
    private fun field(hint: String, value: String, secret: Boolean = false) = EditText(this).apply {
        this.hint = hint; setText(value); setHintTextColor(0xff8d9199.toInt()); setTextColor(Theme.text); setTextSize(0, px(20).toFloat())
        inputType = InputType.TYPE_CLASS_TEXT or if (secret) InputType.TYPE_TEXT_VARIATION_PASSWORD else InputType.TYPE_TEXT_VARIATION_URI
        typeface = Theme.face(false); isSingleLine = true; background = plate(Theme.high, Theme.high)
        if (secret) transformationMethod = PasswordTransformationMethod.getInstance() // after isSingleLine, which would undo it
        setPadding(px(22), 0, px(22), 0)
        imeOptions = EditorInfo.IME_ACTION_NEXT or EditorInfo.IME_FLAG_NO_EXTRACT_UI
        setOnKeyListener { v, k, e -> // up and down always change field; by itself a field moves its text cursor first
            val way = when (k) { KeyEvent.KEYCODE_DPAD_UP -> View.FOCUS_UP; KeyEvent.KEYCODE_DPAD_DOWN -> View.FOCUS_DOWN; else -> 0 }
            if (way != 0 && e.action == KeyEvent.ACTION_DOWN) v.focusSearch(way)?.requestFocus()
            way != 0
        }
    }

    override fun ask(title: String, text: String, done: (String) -> Unit) {
        val edit = field("", text).apply { imeOptions = EditorInfo.IME_ACTION_DONE or EditorInfo.IME_FLAG_NO_EXTRACT_UI; selectAll() }
        val box = FrameLayout(this).apply { setPadding(px(24), px(16), px(24), 0); addView(edit, -1, px(56)) }
        val dialog = AlertDialog.Builder(this).setTitle(title).setView(box)
            .setPositiveButton("OK") { _, _ -> done(edit.text.toString()) }.setNegativeButton("Cancel", null).create()
        edit.setOnEditorActionListener { _, _, _ -> dialog.dismiss(); done(edit.text.toString()); true }
        dialog.setOnDismissListener { ui.requestFocus() }
        dialog.window?.setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_STATE_VISIBLE)
        dialog.show()
    }

    override fun login(playlist: Boolean) {
        store.clearError()
        val address = field(if (playlist) "Playlist address, like https://example.com/list.m3u" else "Server address, like https://example.com", if (playlist) store.playlist else store.server)
        val user = field("Username", store.user); val pass = field("Password", store.pass, true)
        val epg = field("Guide address (optional)", if (playlist) store.playlistEpg else store.epgUrl)
        val problem = label("", 19, Theme.error)
        val connect = Button(this).apply {
            text = "Connect"; isAllCaps = false; typeface = Theme.face(true); setTextSize(0, px(20).toFloat()); setTextColor(Theme.secondaryInk); background = plate(Theme.secondary, Theme.secondary); stateListAnimator = null
        }
        val before = store.changed
        fun close() { store.changed = before; root.removeView(form); form = null; ui.visibility = View.VISIBLE; ui.requestFocus(); before() }
        store.changed = { problem.text = store.error; connect.text = if (store.busy) "Connecting…" else "Connect"; before() }
        val done = { close(); ui.show("browse") }
        connect.setOnClickListener {
            if (store.busy) return@setOnClickListener
            if (playlist) store.openPlaylist(address.text.toString(), epg.text.toString(), done)
            else store.login(address.text.toString(), user.text.toString(), pass.text.toString(), epg.text.toString(), done)
        }
        val left = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            addView(label("Zapframe", 60, Theme.primary, true))
            addView(label(if (playlist) "Enter the address of an M3U playlist." else "Sign in with the Xtream Codes details from your TV provider or your own server.", 21, Theme.text))
            addView(label("Typing is easier with the Fire TV app on a phone.", 17, Theme.dim).apply { setPadding(0, px(12), 0, px(12)) }); addView(problem)
        }
        val right = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            for (f in if (playlist) listOf(address, epg, connect) else listOf(address, user, pass, epg, connect))
                addView(f, LinearLayout.LayoutParams(-1, px(58)).apply { bottomMargin = px(12) })
        }
        form = LinearLayout(this).apply {
            background = GradientDrawable().apply { setColor(Theme.surface); cornerRadius = px(40).toFloat() }
            setPadding(px(60), px(40), px(60), 0)
            addView(left, LinearLayout.LayoutParams(0, -2, 1f).apply { rightMargin = px(48) }); addView(right, LinearLayout.LayoutParams(0, -2, 1.2f))
            isFocusable = false
        }
        cancel = ::close
        ui.visibility = View.INVISIBLE
        root.addView(form, FrameLayout.LayoutParams(-1, -1, Gravity.CENTER).apply { val m = px(20); setMargins(m, m, m, m) })
        (if (address.text.isEmpty()) address else connect).requestFocus()
    }
    private var cancel: () -> Unit = {}
    override fun dispatchKeyEvent(e: KeyEvent): Boolean {
        if (form != null && e.keyCode == KeyEvent.KEYCODE_BACK) { if (e.action == KeyEvent.ACTION_UP) cancel(); return true }
        return super.dispatchKeyEvent(e)
    }
}
