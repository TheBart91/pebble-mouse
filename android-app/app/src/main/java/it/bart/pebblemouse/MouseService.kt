package it.bart.pebblemouse

import android.accessibilityservice.AccessibilityService
import android.accessibilityservice.GestureDescription
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.SharedPreferences
import android.graphics.Path
import android.graphics.PixelFormat
import android.graphics.Point
import android.hardware.display.DisplayManager
import android.media.AudioManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import android.view.Display
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.WindowManager
import android.view.accessibility.AccessibilityEvent
import android.view.accessibility.AccessibilityNodeInfo
import android.annotation.TargetApi
import org.json.JSONObject
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min

/**
 * Servizio di accessibilità: disegna il cursore in overlay, simula i gesti e
 * tiene acceso il server WebSocket finché il servizio è attivo.
 */
class MouseService : AccessibilityService(), SharedPreferences.OnSharedPreferenceChangeListener {

    private val main = Handler(Looper.getMainLooper())
    private var wm: WindowManager? = null
    private var cursor: CursorView? = null
    private var params: WindowManager.LayoutParams? = null
    private var server: CommandServer? = null
    private var udp: UdpServer? = null

    /** Posizione della punta del cursore, in pixel dello schermo. */
    private var x = 0f
    private var y = 0f
    private var sensitivity = Prefs.DEFAULT_SENS
    private var acceleration = true
    private var density = 1f

    /** Schermo su cui stanno cursore e gesti: quello del dispositivo o quello esterno (DeX). */
    private var displayId = Display.DEFAULT_DISPLAY
    private val displayListener = object : DisplayManager.DisplayListener {
        override fun onDisplayAdded(id: Int) = refreshDisplay()
        override fun onDisplayRemoved(id: Int) = refreshDisplay()
        override fun onDisplayChanged(id: Int) = refreshDisplay()
    }

    // Trascinamento (down ... move ... up) fatto con tratti di gesto concatenati.
    private var dragStroke: GestureDescription.StrokeDescription? = null
    private var dragBusy = false
    private var dragRelease = false
    private var dragX = 0f
    private var dragY = 0f

    // Scroll: singolo, o continuo se il tasto dell'orologio resta premuto.
    private var scrollDir = ""
    private var scrollAt = 0L          // ultimo comando ricevuto
    private var scrollBusy = false     // un gesto di scroll e' in corso
    private var scrollNext = false     // un altro comando e' arrivato nel frattempo

    private val hideCursor = Runnable { cursor?.visibility = View.INVISIBLE }

    // ---------------------------------------------------------------- ciclo di vita

    override fun onServiceConnected() {
        super.onServiceConnected()
        getSystemService(DisplayManager::class.java)?.registerDisplayListener(displayListener, main)
        attachTo(chooseDisplay())

        sensitivity = Prefs.sensitivity(this)
        acceleration = Prefs.acceleration(this)
        Prefs.pin(this) // genera il PIN prima di ascoltare le modifiche
        Prefs.get(this).registerOnSharedPreferenceChangeListener(this)

        ServiceStatus.serviceOn = true
        ServiceStatus.changed()
        restartServer()
        // Comandi ricevuti direttamente dall'orologio (PebbleKit Android 2).
        Relay.local = { json -> main.post { handle(json) } }
    }

    override fun onAccessibilityEvent(event: AccessibilityEvent?) {}

    override fun onInterrupt() {}

    override fun onUnbind(intent: Intent?): Boolean {
        shutdown()
        return super.onUnbind(intent)
    }

    override fun onDestroy() {
        shutdown()
        super.onDestroy()
    }

    override fun onSharedPreferenceChanged(prefs: SharedPreferences?, key: String?) {
        when (key) {
            Prefs.KEY_SENS -> sensitivity = Prefs.sensitivity(this)
            Prefs.KEY_ACCEL -> acceleration = Prefs.acceleration(this)
            Prefs.KEY_EXTERNAL -> refreshDisplay()
            Prefs.KEY_ALWAYS -> scheduleHide()
            Prefs.KEY_PORT, Prefs.KEY_PIN, Prefs.KEY_REMOTE -> restartServer()
        }
    }

    private fun restartServer() {
        val old = server
        val s = CommandServer(Prefs.port(this), Prefs.pin(this), Prefs.allowRemote(this)) { json ->
            main.post { handle(json) }
        }
        server = s
        // Comandi anche via UDP, sulla stessa porta.
        udp?.stop()
        udp = UdpServer(Prefs.port(this), Prefs.pin(this), Prefs.allowRemote(this), { who, on, send ->
            main.post { if (on) NowPlaying.subscribe(this, who, send) else NowPlaying.unsubscribe(who) }
        }) { json ->
            main.post { handle(json) }
        }.also { it.start() }
        Thread {
            try { old?.stop(500) } catch (_: Exception) {}
            ServiceStatus.listening = false
            ServiceStatus.wsClients = 0
            ServiceStatus.lastError = null
            ServiceStatus.changed()
            s.start()
        }.start()
    }

    private fun shutdown() {
        Prefs.get(this).unregisterOnSharedPreferenceChangeListener(this)
        getSystemService(DisplayManager::class.java)?.unregisterDisplayListener(displayListener)
        server?.let { s -> Thread { try { s.stop(500) } catch (_: Exception) {} }.start() }
        server = null
        udp?.stop()
        udp = null
        Relay.local = null
        NowPlaying.clear()
        removeCursor()
        dragStroke = null
        scrollBusy = false
        ServiceStatus.serviceOn = false
        ServiceStatus.listening = false
        ServiceStatus.wsClients = 0
        ServiceStatus.changed()
    }

    // ---------------------------------------------------------------- comandi

    private fun handle(j: JSONObject) {
        if (cursor == null) return
        val type = j.optString("t")
        if (type == "text") Log.d(TAG, "comando: testo (${j.optString("s").length} caratteri)")
        else if (type != "move") Log.d(TAG, "comando: $j")
        when (type) {
            "move" -> move(j.optDouble("dx", 0.0).toFloat(), j.optDouble("dy", 0.0).toFloat())
            "tap" -> if (!endDragIfActive()) tap(TAP_MS)
            "long" -> if (!endDragIfActive()) tap(LONG_MS)
            "down" -> dragDown(j.optLong("hold", HOLD_MS).coerceIn(0L, 3000L))
            "up" -> dragUp()
            "scroll" -> if (!endDragIfActive()) scroll(j.optString("dir", "down"))
            "back" -> performGlobalAction(GLOBAL_ACTION_BACK)
            "home" -> performGlobalAction(GLOBAL_ACTION_HOME)
            "recents" -> performGlobalAction(GLOBAL_ACTION_RECENTS)
            "media" -> media(j.optString("a"))
            "player" -> if (j.optString("a") == "on") NowPlaying.subscribe(this, WATCH) { Relay.localTrack(it) }
                else NowPlaying.unsubscribe(WATCH)
            "text" -> insertText(j.optString("s").take(1000))
        }
    }

    private var wantPlaying = false   // cosa ha chiesto l'ultimo play/pausa
    private var wantAt = 0L

    /**
     * Play e pausa separati: due KEYCODE_MEDIA_PLAY_PAUSE ravvicinati per Android sono il
     * doppio clic delle cuffie, cioè "brano successivo". Subito dopo un comando l'app musicale
     * può non aver ancora cambiato stato: vale quello che è stato chiesto.
     */
    private fun playPauseKey(audio: AudioManager): Int {
        val now = SystemClock.elapsedRealtime()
        val quick = wantAt != 0L && now - wantAt < 1500
        val known = if (quick) wantPlaying else NowPlaying.playing(this)   // null = senza permesso
        val playing = known ?: audio.isMusicActive
        wantPlaying = !playing
        wantAt = now
        return when {
            playing -> KeyEvent.KEYCODE_MEDIA_PAUSE
            known != null -> KeyEvent.KEYCODE_MEDIA_PLAY
            else -> KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE   // magari suona su un altro dispositivo: decide l'app
        }
    }

    /** Play/pausa e brani come i tasti delle cuffie (li riceve l'app che sta suonando); volume dei contenuti. */
    private fun media(action: String) {
        if (action.startsWith("seek:")) {   // barra del tempo trascinata sull'orologio (secondi)
            action.substring(5).toLongOrNull()?.let { NowPlaying.seek(it) }
            return
        }
        val audio = getSystemService(AudioManager::class.java) ?: return
        val key = when (action) {
            "play" -> playPauseKey(audio)
            "next" -> KeyEvent.KEYCODE_MEDIA_NEXT
            "prev" -> KeyEvent.KEYCODE_MEDIA_PREVIOUS
            "vup", "vdown" -> {
                val dir = if (action == "vup") AudioManager.ADJUST_RAISE else AudioManager.ADJUST_LOWER
                audio.adjustStreamVolume(AudioManager.STREAM_MUSIC, dir, AudioManager.FLAG_SHOW_UI)
                return
            }
            else -> return
        }
        audio.dispatchMediaKeyEvent(KeyEvent(KeyEvent.ACTION_DOWN, key))
        audio.dispatchMediaKeyEvent(KeyEvent(KeyEvent.ACTION_UP, key))
    }

    /**
     * Scrive il testo dettato nel campo che ha il focus, nel punto del cursore.
     * Se c'è una selezione (es. il doppio tap ha selezionato una parola) il testo
     * va dopo, senza cancellarla. Password o campi che rifiutano la scrittura
     * diretta: appunti + incolla.
     */
    private fun insertText(s: String) {
        if (s.isBlank()) return
        // 1) Come una tastiera (Android 13+): scrive nel punto del cursore in quasi tutte le app.
        if (Build.VERSION.SDK_INT >= 33 && commitAsKeyboard(s)) return
        // 2) Scrittura diretta nel campo con il focus.
        val node = findFocus(AccessibilityNodeInfo.FOCUS_INPUT)
        Log.d(TAG, "testo: campo = " + (node?.let {
            "${it.className} app=${it.packageName} modificabile=${it.isEditable} password=${it.isPassword}"
        } ?: "nessuno"))
        if (node != null && node.isEditable && !node.isPassword && setTextAtCursor(node, s)) return
        // 3) Appunti + incolla.
        toClipboard(s)
        val ok = node?.performAction(AccessibilityNodeInfo.ACTION_PASTE) ?: false
        Log.d(TAG, "testo: incollato dagli appunti ${if (ok) "ok" else "non riuscito (resta negli appunti)"}")
    }

    @TargetApi(33)
    private fun commitAsKeyboard(s: String): Boolean {
        val ic = inputMethod?.currentInputConnection
        if (ic == null) {
            Log.d(TAG, "testo: nessuna connessione di input (tastiera)")
            return false
        }
        // Se c'è una selezione (es. parola selezionata dal doppio tap) il testo va dopo.
        val sur = ic.getSurroundingText(1, 1, 0)
        var before = ""
        var after = ""
        if (sur != null) {
            val txt = sur.text.toString()
            val a = sur.selectionStart.coerceIn(0, txt.length)
            val b = sur.selectionEnd.coerceIn(0, txt.length)
            if (a != b) {
                val end = sur.offset + max(a, b)
                ic.setSelection(end, end)
            }
            after = txt.substring(max(a, b)).take(1)
            before = txt.substring(0, max(a, b)).takeLast(1)
        }
        val ins = (if (before.isNotEmpty() && !before[0].isWhitespace()) " " else "") + s +
            (if (after.isNotEmpty() && !after[0].isWhitespace()) " " else "")
        ic.commitText(ins, 1, null)
        Log.d(TAG, "testo: scritto come tastiera")
        return true
    }

    private fun setTextAtCursor(node: AccessibilityNodeInfo, s: String): Boolean {
        val cur = if (node.isShowingHintText) "" else node.text?.toString().orEmpty()
        var pos = max(node.textSelectionStart, node.textSelectionEnd)
        if (pos < 0 || pos > cur.length) pos = cur.length
        val before = cur.substring(0, pos)
        val after = cur.substring(pos)
        val ins = (if (before.isNotEmpty() && !before.last().isWhitespace()) " " else "") + s +
            (if (after.isNotEmpty() && !after.first().isWhitespace()) " " else "")
        val args = Bundle().apply {
            putCharSequence(AccessibilityNodeInfo.ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE, before + ins + after)
        }
        if (!node.performAction(AccessibilityNodeInfo.ACTION_SET_TEXT, args)) return false
        val c = pos + ins.length
        node.performAction(AccessibilityNodeInfo.ACTION_SET_SELECTION, Bundle().apply {
            putInt(AccessibilityNodeInfo.ACTION_ARGUMENT_SELECTION_START_INT, c)
            putInt(AccessibilityNodeInfo.ACTION_ARGUMENT_SELECTION_END_INT, c)
        })
        Log.d(TAG, "testo: scritto nel campo")
        return true
    }

    private fun toClipboard(s: String) {
        val cm = getSystemService(ClipboardManager::class.java) ?: return
        cm.setPrimaryClip(ClipData.newPlainText("Pebble Mouse", s))
    }

    private fun move(dx: Float, dy: Float) {
        if (!dx.isFinite() || !dy.isFinite()) return
        val cdx = dx.coerceIn(-MAX_DELTA, MAX_DELTA)
        val cdy = dy.coerceIn(-MAX_DELTA, MAX_DELTA)
        val k = sensitivity * density * accelGain(cdx, cdy)
        val size = screenSize()
        x = (x + cdx * k).coerceIn(0f, size.x - 1f)
        y = (y + cdy * k).coerceIn(0f, size.y - 1f)
        updateCursor()
        if (dragStroke != null) pumpDrag()
    }

    /**
     * Accelerazione: l'orologio manda un "move" ogni ~40 ms, quindi la lunghezza
     * del delta misura la velocità del dito. Lento (2 px) ≈ ×0,7 per la precisione,
     * medio (6 px) ×1, veloce (18 px) ×2, fino a ×3.
     */
    private fun accelGain(dx: Float, dy: Float): Float {
        if (!acceleration) return 1f
        val v = hypot(dx, dy)
        return (ACCEL_BASE + v / ACCEL_SPEED).coerceIn(ACCEL_BASE, ACCEL_MAX)
    }

    private fun tap(durationMs: Long) {
        updateCursor()
        val path = Path().apply { moveTo(x, y) }
        dispatch(GestureDescription.StrokeDescription(path, 0, durationMs))
    }

    /**
     * "up" = mostra il contenuto più in alto (il dito scorre verso il basso), come la rotella del mouse.
     * Il gesto parte vicino al cursore ma lontano dai bordi, per non aprire la tendina
     * delle notifiche o attivare il gesto "indietro" dai lati.
     */
    private fun scroll(dir: String) {
        val now = SystemClock.elapsedRealtime()
        val held = dir == scrollDir && now - scrollAt < SCROLL_HELD_MS
        scrollDir = dir
        scrollAt = now
        if (scrollBusy) { scrollNext = true; return }   // mai interrompere quello in corso
        if (held) scrollGrip() else scrollOnce()
    }

    /** Pressione singola: uno scorrimento breve. */
    private fun scrollOnce() {
        val s = scrollLine(SCROLL_FRACTION) ?: return
        scrollNext = false
        scrollBusy = true
        val path = Path().apply { moveTo(s.x, s.y); lineTo(s.x + s.dx * s.length, s.y + s.dy * s.length) }
        Log.d(TAG, "scroll $scrollDir: singolo da (${s.x.toInt()},${s.y.toInt()})")
        dispatch(GestureDescription.StrokeDescription(path, 0, SCROLL_MS)) { ok ->
            scrollBusy = false
            Log.d(TAG, "scroll ${if (ok) "completato" else "annullato"}")
            if (ok && scrollNext) scrollGrip()
        }
    }

    /**
     * Tasto tenuto: il dito resta appoggiato e scorre a velocità costante finché arrivano
     * comandi, invece di staccarsi a ogni ripetizione. A fine corsa si riappoggia e continua.
     */
    private fun scrollGrip() {
        val s = scrollLine(SCROLL_GRIP) ?: return
        val size = screenSize()
        val speed = min(size.x, size.y) * SCROLL_FRACTION / SCROLL_MS   // la stessa della pressione singola
        Log.d(TAG, "scroll $scrollDir: continuo da (${s.x.toInt()},${s.y.toInt()}) per ${s.length.toInt()} px")
        scrollSegment(null, s, 0f, speed, scrollDir)
    }

    private fun scrollSegment(prev: GestureDescription.StrokeDescription?, s: ScrollLine, done: Float, speed: Float, dir: String) {
        val to = min(done + speed * SCROLL_SEGMENT_MS, s.length)
        val ms = max(((to - done) / speed).toLong(), 1L)
        val last = scrollExpired() || dir != scrollDir || s.length - to < speed * SCROLL_SEGMENT_MS / 2
        val path = Path().apply {
            moveTo(s.x + s.dx * done, s.y + s.dy * done)
            lineTo(s.x + s.dx * to, s.y + s.dy * to)
        }
        val stroke = try {
            prev?.continueStroke(path, 0, ms, !last) ?: GestureDescription.StrokeDescription(path, 0, ms, !last)
        } catch (e: IllegalArgumentException) {
            scrollBusy = false; return
        }
        scrollBusy = true
        dispatch(stroke) { ok ->
            scrollBusy = false
            when {
                !ok -> Log.d(TAG, "scroll annullato")
                !last -> scrollSegment(stroke, s, to, speed, dir)
                scrollExpired() -> Log.d(TAG, "scroll fine")
                else -> scrollGrip()
            }
        }
    }

    /** Da un po' non arrivano ripetizioni: il tasto è stato lasciato. */
    private fun scrollExpired() = SystemClock.elapsedRealtime() - scrollAt >= SCROLL_GRACE_MS

    private class ScrollLine(val x: Float, val y: Float, val dx: Float, val dy: Float, val length: Float)

    /** Linea del dito, vicino al cursore ma lontano dai bordi. La corsa breve parte dal cursore, quella lunga e' centrata su di esso. */
    private fun scrollLine(fraction: Float): ScrollLine? {
        updateCursor()
        val size = screenSize()
        val dx = when (scrollDir) { "left" -> 1f; "right" -> -1f; else -> 0f }
        val dy = when (scrollDir) { "up" -> 1f; "down" -> -1f; else -> 0f }
        if (dx == 0f && dy == 0f) return null
        val mx = max(48 * density, size.x * 0.08f)
        val my = max(64 * density, size.y * 0.10f)
        val single = fraction == SCROLL_FRACTION
        val side = if (dx != 0f) size.x - 2 * mx else size.y - 2 * my
        val length = min(side, (if (single) min(size.x, size.y) else if (dx != 0f) size.x else size.y) * fraction)
        val back = if (single) 0f else length / 2
        val sx = (x - dx * back).coerceIn(mx + max(0f, -dx * length), size.x - mx - max(0f, dx * length))
        val sy = (y - dy * back).coerceIn(my + max(0f, -dy * length), size.y - my - max(0f, dy * length))
        return ScrollLine(sx, sy, dx, dy, length)
    }

    // ---------------------------------------------------------------- trascinamento

    private fun dragDown(holdMs: Long) {
        if (dragStroke != null) return
        updateCursor()
        cursor?.dragging = true
        dragX = x
        dragY = y
        dragRelease = false
        val s = GestureDescription.StrokeDescription(Path().apply { moveTo(x, y) }, 0, max(holdMs, 1L), true)
        dragStroke = s
        dragBusy = true
        dispatch(s) { ok ->
            dragBusy = false
            if (ok) pumpDrag() else resetDrag()
        }
    }

    private fun dragUp() {
        if (dragStroke == null) return
        dragRelease = true
        pumpDrag()
    }

    /** Se c'è un trascinamento in corso lo chiude e restituisce true. */
    private fun endDragIfActive(): Boolean {
        if (dragStroke == null) return false
        dragUp()
        return true
    }

    /** Manda il prossimo tratto del trascinamento quando il precedente è finito. */
    private fun pumpDrag() {
        val prev = dragStroke ?: return
        if (dragBusy) return
        val moved = x != dragX || y != dragY
        if (!moved && !dragRelease) return
        val last = dragRelease
        val path = Path().apply {
            moveTo(dragX, dragY)
            if (moved) lineTo(x, y)
        }
        val s = try {
            prev.continueStroke(path, 0, DRAG_SEGMENT_MS, !last)
        } catch (e: IllegalArgumentException) {
            resetDrag(); return
        }
        dragX = x
        dragY = y
        dragStroke = s
        dragBusy = true
        dispatch(s) { ok ->
            dragBusy = false
            if (!ok || last) resetDrag() else pumpDrag()
        }
    }

    private fun resetDrag() {
        dragStroke = null
        dragBusy = false
        dragRelease = false
        cursor?.dragging = false
        updateCursor()
    }

    // ---------------------------------------------------------------- utilità

    private fun dispatch(stroke: GestureDescription.StrokeDescription, onEnd: ((Boolean) -> Unit)? = null) {
        val gesture = GestureDescription.Builder().addStroke(stroke).setDisplayId(displayId).build()
        val accepted = dispatchGesture(gesture, object : GestureResultCallback() {
            override fun onCompleted(gestureDescription: GestureDescription?) { onEnd?.invoke(true) }
            override fun onCancelled(gestureDescription: GestureDescription?) { onEnd?.invoke(false) }
        }, main)
        if (!accepted) onEnd?.invoke(false)
    }

    // ---------------------------------------------------------------- schermi

    /**
     * Con "Usa lo schermo esterno" acceso sceglie il monitor collegato (Samsung DeX
     * o schermo esteso), se c'è; altrimenti lo schermo del dispositivo.
     */
    private fun chooseDisplay(): Display? {
        val dm = getSystemService(DisplayManager::class.java) ?: return null
        val all = dm.displays
        Log.d(TAG, "schermi: " + all.joinToString { d ->
            val p = realSize(d)
            "${d.displayId} '${d.name}' ${p.x}x${p.y} flags=${d.flags} state=${d.state}"
        })
        val def = dm.getDisplay(Display.DEFAULT_DISPLAY)
        if (!Prefs.externalDisplay(this)) return def
        val ext = all.filter {
            it.displayId != Display.DEFAULT_DISPLAY && it.isValid &&
                (it.flags and Display.FLAG_PRIVATE) == 0 &&
                it.state != Display.STATE_OFF
        }.maxByOrNull { d -> realSize(d).let { it.x.toLong() * it.y } }
        return ext ?: def
    }

    /** Ricontrolla gli schermi: se è cambiato quello da usare, sposta lì il cursore. */
    private fun refreshDisplay() {
        if (!ServiceStatus.serviceOn) return
        val d = chooseDisplay()
        val id = d?.displayId ?: Display.DEFAULT_DISPLAY
        if (id != displayId || cursor == null) {
            attachTo(d)
        } else {
            // Stesso schermo (rotazione o risoluzione cambiata): tieni il cursore dentro.
            val size = screenSize()
            x = x.coerceIn(0f, size.x - 1f)
            y = y.coerceIn(0f, size.y - 1f)
            if (cursor?.visibility == View.VISIBLE) updateCursor()
        }
    }

    /** Mette il cursore al centro dello schermo [d] (null = schermo del dispositivo). */
    private fun attachTo(d: Display?) {
        removeCursor()
        dragStroke = null
        dragBusy = false
        dragRelease = false
        displayId = d?.displayId ?: Display.DEFAULT_DISPLAY
        val ctx: Context = if (d == null || displayId == Display.DEFAULT_DISPLAY) this else try {
            createDisplayContext(d).createWindowContext(WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY, null)
        } catch (e: Exception) {
            Log.w(TAG, "schermo ${d.displayId} non utilizzabile", e)
            displayId = Display.DEFAULT_DISPLAY
            this
        }
        density = ctx.resources.displayMetrics.density
        val size = screenSize()
        x = size.x / 2f
        y = size.y / 2f
        try {
            addCursor(ctx)
        } catch (e: Exception) {
            Log.w(TAG, "overlay non consentito sullo schermo $displayId", e)
            if (displayId != Display.DEFAULT_DISPLAY) { attachTo(null); return }
        }
        ServiceStatus.display = if (displayId == Display.DEFAULT_DISPLAY) "" else (d?.name ?: getString(R.string.external_display))
        ServiceStatus.changed()
        Log.d(TAG, "cursore sullo schermo $displayId (${size.x}x${size.y})")
    }

    private fun removeCursor() {
        main.removeCallbacks(hideCursor)
        cursor?.let { c -> try { wm?.removeView(c) } catch (_: Exception) {} }
        cursor = null
        params = null
    }

    private fun realSize(d: Display): Point {
        val p = Point()
        @Suppress("DEPRECATION")
        d.getRealSize(p)
        return p
    }

    private fun addCursor(ctx: Context) {
        val w = ctx.getSystemService(WindowManager::class.java)
        val c = CursorView(ctx)
        val p = WindowManager.LayoutParams(
            c.sizePx, c.sizePx,
            WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
                WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE or
                WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN or
                WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS,
            PixelFormat.TRANSLUCENT,
        ).apply {
            gravity = Gravity.TOP or Gravity.START
            layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
            fitInsetsTypes = 0
            title = "PebbleMouseCursor"
            this.x = (this@MouseService.x - c.tipPx).toInt()
            this.y = (this@MouseService.y - c.tipPx).toInt()
        }
        w.addView(c, p)
        wm = w
        cursor = c
        params = p
        scheduleHide()
    }

    private fun updateCursor() {
        val c = cursor ?: return
        val p = params ?: return
        p.x = (x - c.tipPx).toInt()
        p.y = (y - c.tipPx).toInt()
        c.visibility = View.VISIBLE
        try { wm?.updateViewLayout(c, p) } catch (_: Exception) {}
        scheduleHide()
    }

    /** Nasconde il cursore dopo HIDE_MS senza movimento, a meno che sia scelto "sempre visibile". */
    private fun scheduleHide() {
        main.removeCallbacks(hideCursor)
        if (Prefs.alwaysVisible(this)) cursor?.visibility = View.VISIBLE
        else if (dragStroke == null) main.postDelayed(hideCursor, HIDE_MS)
    }

    /** Dimensioni reali dello schermo nella rotazione attuale. */
    private fun screenSize(): Point {
        val display = getSystemService(DisplayManager::class.java)?.getDisplay(displayId)
        val p = display?.let { realSize(it) } ?: Point()
        if (p.x <= 0 || p.y <= 0) {
            p.x = resources.displayMetrics.widthPixels
            p.y = resources.displayMetrics.heightPixels
        }
        return p
    }

    private companion object {
        const val TAG = "PebbleMouse"
        const val WATCH = "watch"   // chi guarda il brano: l'orologio collegato a questo telefono
        const val TAP_MS = 50L
        const val LONG_MS = 800L
        const val HOLD_MS = 600L
        const val SCROLL_MS = 250L
        const val SCROLL_FRACTION = 0.3f
        const val SCROLL_GRIP = 0.6f        // corsa del dito nello scroll continuo (parte dello schermo)
        const val SCROLL_SEGMENT_MS = 100L
        const val SCROLL_HELD_MS = 420L     // comandi piu' vicini di cosi' = tasto tenuto
        const val SCROLL_GRACE_MS = 330L    // senza ripetizioni per questo tempo = tasto lasciato
        const val DRAG_SEGMENT_MS = 30L
        const val HIDE_MS = 10_000L
        const val MAX_DELTA = 200f
        const val ACCEL_BASE = 0.5f
        const val ACCEL_SPEED = 12f
        const val ACCEL_MAX = 3f
    }
}
