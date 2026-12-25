package it.bart.pebblemouse

import android.os.SystemClock
import android.util.Log
import org.java_websocket.WebSocket
import org.java_websocket.framing.Framedata
import org.java_websocket.framing.PongFrame
import org.java_websocket.handshake.ClientHandshake
import org.java_websocket.server.WebSocketServer
import org.json.JSONException
import org.json.JSONObject
import java.net.InetAddress
import java.net.InetSocketAddress
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

/**
 * Server WebSocket che riceve i comandi (vedi PROTOCOL.md).
 *
 * Sicurezza:
 *  - in modalità Locale (allowRemote = false) accetta solo connessioni da 127.0.0.1;
 *  - il primo messaggio deve essere {"t":"hello","pin":"..."} entro 5 secondi;
 *  - dopo 5 PIN sbagliati lo stesso indirizzo viene bloccato per 60 secondi.
 *
 * I comandi validi vengono passati a [onCommand] dal thread del server.
 */
class CommandServer(
    port: Int,
    private val pin: String,
    private val allowRemote: Boolean,
    private val onCommand: (JSONObject) -> Unit,
) : WebSocketServer(InetSocketAddress(port)) {

    private val authed: MutableSet<WebSocket> = ConcurrentHashMap.newKeySet()
    private val failures = ConcurrentHashMap<InetAddress, Failure>()
    private val timer = Executors.newSingleThreadScheduledExecutor()

    private class Failure(var count: Int, val since: Long)

    init {
        isReuseAddr = true
        connectionLostTimeout = 30
        timer.scheduleAtFixedRate({ latencyTick() }, 1, 1, TimeUnit.SECONDS)
    }

    override fun onStart() {
        ServiceStatus.listening = true
        ServiceStatus.lastError = null
        ServiceStatus.changed()
    }

    override fun onOpen(conn: WebSocket, handshake: ClientHandshake) {
        val addr = conn.remoteSocketAddress?.address
        if (addr == null) {
            conn.close(4000, "no address"); return
        }
        if (!addr.isLoopbackAddress && !allowRemote) {
            conn.close(4003, "remote disabled"); return
        }
        if (isLocked(addr)) {
            conn.close(4029, "too many attempts"); return
        }
        timer.schedule({
            if (conn.isOpen && conn !in authed) conn.close(4008, "auth timeout")
        }, AUTH_TIMEOUT_S, TimeUnit.SECONDS)
    }

    override fun onMessage(conn: WebSocket, message: String) {
        val json = try { JSONObject(message) } catch (e: JSONException) { return }
        val type = json.optString("t")

        if (conn !in authed) {
            val addr = conn.remoteSocketAddress?.address
            if (type == "hello" && json.optString("pin") == pin) {
                authed += conn
                addr?.let { failures.remove(it) }
                conn.send("{\"t\":\"ok\"}")
                ServiceStatus.wsClients = authed.size
                ServiceStatus.lastClient = addr?.hostAddress
                ServiceStatus.changed()
            } else {
                addr?.let { registerFailure(it) }
                conn.send("{\"t\":\"err\",\"msg\":\"pin\"}")
                conn.close(4001, "bad pin")
            }
            return
        }

        if (type == "move") stats.arrived(SystemClock.elapsedRealtime())
        // Risposta immediata (un pong WebSocket, che il client scarta senza
        // passarlo al JavaScript): il dispositivo trasmette a ogni comando, così la
        // conferma TCP parte subito e la radio Wi-Fi non si riaddormenta.
        try { conn.sendFrame(PongFrame()) } catch (_: Exception) {}
        when (type) {
            "ping" -> conn.send("{\"t\":\"pong\"}")
            "hello" -> conn.send("{\"t\":\"ok\"}")
            "route" -> route(conn, json)
            else -> onCommand(json)
        }
    }

    // ---------------------------------------------------------------- misura latenza
    //
    // Ogni 5 s scrive nel log (tag PebbleMouseLat) gli intervalli di arrivo dei
    // "move" (l'orologio ne manda uno ogni ~40 ms mentre muovi il dito) e il tempo
    // di andata e ritorno della rete misurato con i ping WebSocket.

    private val stats = LatencyStats()
    private val pingSent = ConcurrentHashMap<WebSocket, Long>()

    private fun latencyTick() {
        val now = SystemClock.elapsedRealtime()
        for (c in authed) {
            if (!c.isOpen) continue
            pingSent[c] = now
            try { c.sendPing() } catch (_: Exception) {}
        }
        stats.report()?.let { Log.i(LAT_TAG, it) }
    }

    override fun onWebsocketPong(conn: WebSocket, f: Framedata) {
        val sent = pingSent.remove(conn) ?: return
        stats.rtt(SystemClock.elapsedRealtime() - sent)
    }

    class LatencyStats {
        private var last = 0L
        private var moves = 0
        private val gaps = ArrayList<Long>()
        private val rtts = ArrayList<Long>()
        private var lastReport = SystemClock.elapsedRealtime()

        @Synchronized fun arrived(now: Long) {
            moves++
            // Pause oltre 1 s = dito fermo, non ritardo: non contano.
            if (last != 0L && now - last < 1000) gaps += now - last
            last = now
        }

        @Synchronized fun rtt(ms: Long) { rtts += ms }

        @Synchronized fun report(): String? {
            val now = SystemClock.elapsedRealtime()
            if (now - lastReport < 5000) return null
            lastReport = now
            val g = gaps.sorted()
            val r = rtts.sorted()
            gaps.clear(); rtts.clear()
            val m = moves; moves = 0
            if (m == 0) return null
            fun p(l: List<Long>, q: Double) = if (l.isEmpty()) "-" else l[((l.size - 1) * q).toInt()].toString()
            return "move=$m intervalli ms: mediana=${p(g, .5)} p90=${p(g, .9)} max=${p(g, 1.0)} " +
                ">80=${g.count { it > 80 }} >150=${g.count { it > 150 }} " +
                // L'orologio non manda più di un "move" ogni ~25 ms: arrivi più fitti
                // vogliono dire messaggi trattenuti per strada e poi consegnati insieme.
                "ammucchiati(<10)=${g.count { it < 10 }} | " +
                "rtt ms: min=${p(r, 0.0)} mediana=${p(r, .5)} max=${p(r, 1.0)} (n=${r.size})"
        }
    }

    /**
     * Il PebbleKit JS sceglie dove vanno i comandi che l'app
     * riceve direttamente dall'orologio (vedi [Relay]). Solo dallo stesso dispositivo.
     * {"t":"route","mode":"local"} oppure {"t":"route","mode":"remote","host":"...","port":8765,"pin":"..."}
     */
    private fun route(conn: WebSocket, json: JSONObject) {
        if (conn.remoteSocketAddress?.address?.isLoopbackAddress != true) return
        val remote = json.optString("mode") == "remote"
        val host = json.optString("host").filter { it.isLetterOrDigit() || it in ".:-" }.take(64)
        val port = json.optInt("port", Prefs.DEFAULT_PORT).coerceIn(1, 65535)
        val pin = json.optString("pin").filter { it.isDigit() }.take(6)
        conn.send("{\"t\":\"route-ok\"}")
        if (remote && host.isEmpty()) {
            Relay.clear(conn)
            conn.send("{\"t\":\"status\",\"c\":\"no-wifi-ip\"}")
            return
        }
        Relay.setRoute(conn, if (remote) host else null, port, pin, { track ->
            if (conn.isOpen) conn.send(track.toString())
        }) { s ->
            if (conn.isOpen) conn.send(JSONObject().put("t", "status").put("c", s).toString())
        }
    }

    override fun onClose(conn: WebSocket, code: Int, reason: String?, remote: Boolean) {
        Relay.clear(conn)
        if (authed.remove(conn)) {
            ServiceStatus.wsClients = authed.size
            ServiceStatus.changed()
        }
    }

    override fun onError(conn: WebSocket?, ex: Exception) {
        // conn == null: errore del server stesso (es. porta già occupata).
        if (conn == null) {
            ServiceStatus.listening = false
            ServiceStatus.lastError = ex.message ?: ex.javaClass.simpleName
            ServiceStatus.changed()
        }
    }

    override fun stop(timeout: Int) {
        timer.shutdownNow()
        super.stop(timeout)
    }

    private fun isLocked(a: InetAddress): Boolean {
        val f = failures[a] ?: return false
        if (System.currentTimeMillis() - f.since > LOCK_MS) {
            failures.remove(a); return false
        }
        return f.count >= MAX_FAILURES
    }

    private fun registerFailure(a: InetAddress) {
        val now = System.currentTimeMillis()
        failures.compute(a) { _, f ->
            if (f == null || now - f.since > LOCK_MS) Failure(1, now) else f.apply { count++ }
        }
    }

    private companion object {
        const val AUTH_TIMEOUT_S = 5L
        const val MAX_FAILURES = 5
        const val LOCK_MS = 60_000L
        const val LAT_TAG = "PebbleMouseLat"
    }
}
