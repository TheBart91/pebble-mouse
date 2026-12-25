package it.bart.pebblemouse

import android.util.Log
import org.json.JSONObject

/**
 * Smista i comandi che arrivano
 * direttamente dall'orologio (PebbleListenerService).
 *
 * La strada la sceglie il PebbleKit JS, che resta collegato al server WebSocket
 * locale e manda {"t":"route",...} con le impostazioni dell'app Pebble:
 *  - Locale (telefono): i comandi vanno subito al servizio di accessibilità di questo dispositivo;
 *  - Wi-Fi: i comandi vanno a un altro dispositivo via UDP ([UdpClient]).
 * Senza una strada scelta (JS non collegato) i comandi vengono ignorati:
 * così non arrivano mai due volte.
 */
object Relay {
    private const val TAG = "PebbleMouseRelay"

    /** Comandi per il cursore di questo dispositivo; lo imposta MouseService. */
    @Volatile var local: ((JSONObject) -> Unit)? = null

    private var owner: Any? = null
    private var remote: UdpClient? = null
    private var isLocal = false
    private var report: ((String) -> Unit)? = null
    private var onTrack: ((JSONObject) -> Unit)? = null

    /**
     * Imposta la strada. [owner] è la connessione WebSocket del JS: quando si
     * chiude, [clear] spegne la strada. [report] riceve i codici di stato per l'orologio,
     * [onTrack] il brano in riproduzione ([NowPlaying]).
     */
    @Synchronized
    fun setRoute(
        owner: Any, remoteHost: String?, port: Int, pin: String,
        onTrack: (JSONObject) -> Unit, report: (String) -> Unit,
    ) {
        stopRemote()
        this.onTrack = onTrack
        this.owner = owner
        this.report = report
        if (remoteHost.isNullOrEmpty()) {
            isLocal = true
            Log.i(TAG, "strada: locale")
            report("phone-ok")
        } else {
            isLocal = false
            Log.i(TAG, "strada: Wi-Fi $remoteHost:$port (UDP)")
            remote = UdpClient(remoteHost, port, pin, { t -> this.onTrack?.invoke(t) }) { s -> this.report?.invoke(s) }
                .also { it.start() }
        }
    }

    /** Il brano di questo dispositivo: conta solo se è lui quello comandato. */
    fun localTrack(track: JSONObject) {
        val send = synchronized(this) { if (isLocal) onTrack else null }
        send?.invoke(track)
    }

    @Synchronized
    fun clear(owner: Any) {
        if (this.owner !== owner) return
        stopRemote()
        this.owner = null
        this.report = null
        this.onTrack = null
        isLocal = false
        Log.i(TAG, "strada spenta (JS scollegato)")
    }

    private fun stopRemote() {
        remote?.stop()
        remote = null
    }

    /** Un comando dall'orologio, già tradotto nel formato di PROTOCOL.md. */
    fun fromWatch(cmd: JSONObject) {
        val r: UdpClient?
        val l: Boolean
        synchronized(this) { r = remote; l = isLocal }
        when {
            l -> local?.invoke(cmd)
            r != null -> r.send(cmd)
        }
    }
}
