package it.bart.pebblemouse

import android.content.ComponentName
import android.content.Context
import android.media.MediaMetadata
import android.media.session.MediaController
import android.media.session.MediaSessionManager
import android.media.session.PlaybackState
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.service.notification.NotificationListenerService
import org.json.JSONObject

/**
 * Serve solo ad avere il permesso "accesso alle notifiche", che Android chiede per
 * sapere quale brano è in riproduzione. Le notifiche non vengono mai lette.
 */
class TrackAccessService : NotificationListenerService()

/**
 * Brano in riproduzione per la pagina player dell'orologio: {"t":"track","st":1,"pos":75,"dur":245,
 * "seek":1,"title":"...","artist":"..."} con st = 0 sconosciuto, 1 in riproduzione, 2 in pausa (tempi in
 * secondi), seek = 1 se ci si può spostare nel brano.
 *
 * Ascolta la musica solo mentre qualcuno ha il player aperto: chi è interessato rinnova
 * l'iscrizione ogni 30 secondi, altrimenti dopo [EXPIRY_MS] scade. Tutto sul thread principale.
 */
object NowPlaying {
    private const val EXPIRY_MS = 75_000L
    private const val REFRESH_MS = 5_000L

    private class Sink(val send: (JSONObject) -> Unit, var until: Long)

    private val main = Handler(Looper.getMainLooper())
    private val sinks = HashMap<Any, Sink>()
    private var app: Context? = null
    private var controller: MediaController? = null
    private var running = false

    private val callback = object : MediaController.Callback() {
        override fun onPlaybackStateChanged(state: PlaybackState?) = soon()
        override fun onMetadataChanged(metadata: MediaMetadata?) = soon()
        override fun onSessionDestroyed() = soon()
    }
    private val sessionsListener = MediaSessionManager.OnActiveSessionsChangedListener { soon() }
    private val update = Runnable { emit() }
    private val tick = object : Runnable {
        override fun run() {
            val now = SystemClock.elapsedRealtime()
            sinks.values.removeAll { it.until < now }
            if (sinks.isEmpty()) { stop(); return }
            emit()
            main.postDelayed(this, REFRESH_MS)
        }
    }

    private fun component(c: Context) = ComponentName(c, TrackAccessService::class.java)

    fun allowed(c: Context): Boolean =
        c.getSystemService(android.app.NotificationManager::class.java)
            ?.isNotificationListenerAccessGranted(component(c)) == true

    fun subscribe(c: Context, key: Any, send: (JSONObject) -> Unit) {
        app = c.applicationContext
        sinks[key] = Sink(send, SystemClock.elapsedRealtime() + EXPIRY_MS)
        if (!running) start() else send(track())
    }

    fun unsubscribe(key: Any) {
        sinks.remove(key)
        if (sinks.isEmpty()) stop()
    }

    fun clear() {
        sinks.clear()
        stop()
    }

    private fun manager() = app?.getSystemService(MediaSessionManager::class.java)

    private fun start() {
        running = true
        try {
            app?.let { manager()?.addOnActiveSessionsChangedListener(sessionsListener, component(it), main) }
        } catch (_: SecurityException) {}   // permesso non dato: si manda "sconosciuto"
        main.removeCallbacks(tick)
        main.post(tick)
    }

    private fun stop() {
        running = false
        main.removeCallbacks(tick)
        main.removeCallbacks(update)
        manager()?.removeOnActiveSessionsChangedListener(sessionsListener)
        follow(null)
    }

    /** Cambio brano = più avvisi di fila: se ne manda uno solo. */
    private fun soon() {
        main.removeCallbacks(update)
        main.postDelayed(update, 150)
    }

    private fun follow(c: MediaController?) {
        if (c?.sessionToken == controller?.sessionToken) return
        controller?.unregisterCallback(callback)
        controller = c
        c?.registerCallback(callback, main)
    }

    private fun isPlaying(s: PlaybackState?) = when (s?.state) {
        PlaybackState.STATE_PLAYING, PlaybackState.STATE_BUFFERING, PlaybackState.STATE_FAST_FORWARDING,
        PlaybackState.STATE_REWINDING, PlaybackState.STATE_SKIPPING_TO_NEXT,
        PlaybackState.STATE_SKIPPING_TO_PREVIOUS -> true
        else -> false
    }

    /** C'è musica in riproduzione? null = non si può sapere (manca il permesso, o nessun player aperto). */
    fun playing(c: Context): Boolean? = try {
        c.getSystemService(MediaSessionManager::class.java)?.getActiveSessions(component(c))
            ?.ifEmpty { null }?.any { isPlaying(it.playbackState) }
    } catch (_: SecurityException) { null }

    /** L'app che suona permette di spostarsi nel brano (una radio in diretta no). */
    private fun canSeek(): Boolean =
        ((controller?.playbackState?.actions ?: 0L) and PlaybackState.ACTION_SEEK_TO) != 0L

    /** Va al secondo [sec] del brano mostrato sull'orologio. */
    fun seek(sec: Long) {
        val c = controller ?: return
        val dur = c.metadata?.getLong(MediaMetadata.METADATA_KEY_DURATION) ?: 0L
        if (dur <= 0 || !canSeek()) return
        c.transportControls.seekTo((sec * 1000).coerceIn(0L, dur))
    }

    private fun emit() {
        if (!running) return
        val c = app ?: return
        val list = try { manager()?.getActiveSessions(component(c)).orEmpty() } catch (_: SecurityException) { emptyList() }
        // Prima chi sta suonando, altrimenti l'ultima app usata.
        follow(list.firstOrNull { isPlaying(it.playbackState) } ?: list.firstOrNull())
        val t = track()
        sinks.values.toList().forEach { it.send(t) }
    }

    private fun track(): JSONObject {
        val j = JSONObject().put("t", "track")
        val c = controller ?: return j.put("st", 0)
        val m = c.metadata
        val s = c.playbackState
        val playing = isPlaying(s)
        fun text(vararg keys: String) = keys.firstNotNullOfOrNull { k -> m?.getText(k)?.toString()?.trim()?.ifEmpty { null } }.orEmpty().take(100)
        val dur = (m?.getLong(MediaMetadata.METADATA_KEY_DURATION) ?: 0L).coerceAtLeast(0L)
        var pos = s?.position ?: -1L
        if (s != null && pos >= 0 && s.state == PlaybackState.STATE_PLAYING && s.lastPositionUpdateTime > 0) {
            pos += ((SystemClock.elapsedRealtime() - s.lastPositionUpdateTime) * s.playbackSpeed).toLong()
        }
        if (dur > 0) pos = pos.coerceAtMost(dur)
        return j.put("st", if (s == null) 0 else if (playing) 1 else 2)
            .put("pos", if (pos < 0) -1 else pos / 1000)
            .put("dur", dur / 1000)
            .put("seek", if (dur > 0 && canSeek()) 1 else 0)
            .put("title", text(MediaMetadata.METADATA_KEY_TITLE, MediaMetadata.METADATA_KEY_DISPLAY_TITLE))
            .put("artist", text(MediaMetadata.METADATA_KEY_ARTIST, MediaMetadata.METADATA_KEY_ALBUM_ARTIST,
                MediaMetadata.METADATA_KEY_DISPLAY_SUBTITLE))
    }
}
