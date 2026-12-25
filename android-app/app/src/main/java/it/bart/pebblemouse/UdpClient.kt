package it.bart.pebblemouse

import android.os.SystemClock
import android.util.Log
import org.json.JSONObject
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit

/**
 * Manda i comandi a un altro dispositivo via Wi-Fi in UDP (protocollo in [UdpProtocol]).
 *
 * I "move" partono subito e senza conferma: se uno si perde, il successivo
 * porta comunque il cursore avanti, e nessuno resta in coda dietro a lui
 * (con il WebSocket/TCP un pacchetto perso blocca tutti quelli dopo).
 * Gli altri comandi (tap, scroll, testo...) hanno un numero e vengono
 * ritrasmessi finché l'altro dispositivo non conferma.
 *
 * Lo stato per l'orologio va a [report] come codice ("wifi-ok", "wifi-pin"...): lo traduce il JS (PROTOCOL.md).
 */
class UdpClient(
    private val host: String,
    private val port: Int,
    private val pin: String,
    private val onTrack: (JSONObject) -> Unit,
    private val report: (String) -> Unit,
) {
    private val timer = Executors.newSingleThreadScheduledExecutor()
    private val sendLock = Any()
    @Volatile private var socket: DatagramSocket? = null
    @Volatile private var target: InetSocketAddress? = null
    @Volatile private var key: String? = null
    @Volatile private var running = false
    @Volatile private var lastReply = 0L
    @Volatile private var lastHello = 0L
    @Volatile private var blockedUntil = 0L
    private var seq = 0
    private val pending = ConcurrentHashMap<Int, Pending>()
    private var lastStatus = ""

    private class Pending(val data: ByteArray, var tries: Int, var task: ScheduledFuture<*>? = null)

    fun start() {
        running = true
        report("wifi-wait")
        Thread({ receiveLoop() }, "udp-rx").start()
        timer.scheduleAtFixedRate({ tick() }, 0, PING_MS, TimeUnit.MILLISECONDS)
    }

    fun stop() {
        running = false
        timer.shutdownNow()
        socket?.close()
        socket = null
    }

    /** Un comando nel formato di PROTOCOL.md. */
    fun send(cmd: JSONObject) {
        // Si chiama dal thread principale, dove Android vieta la rete: l'invio
        // passa al thread del timer, che tiene anche l'ordine dei comandi.
        try { timer.execute { sendNow(cmd) } } catch (_: Exception) {}
    }

    private fun sendNow(cmd: JSONObject) {
        val k = key ?: return   // non ancora autenticati: il comando si perde (come col WebSocket)
        cmd.put("k", k)
        if (cmd.optString("t") == "move") {
            sendRaw(cmd.toString().toByteArray())
            return
        }
        val n = synchronized(sendLock) { ++seq }
        cmd.put("n", n)
        val p = Pending(cmd.toString().toByteArray(), 0)
        pending[n] = p
        retransmit(n)
    }

    private fun retransmit(n: Int) {
        val p = pending[n] ?: return
        if (!running) return
        if (p.tries >= MAX_TRIES) {
            pending.remove(n)
            Log.w(TAG, "comando $n perso dopo $MAX_TRIES tentativi")
            return
        }
        p.tries++
        sendRaw(p.data)
        try {
            p.task = timer.schedule({ retransmit(n) }, RETRY_MS, TimeUnit.MILLISECONDS)
        } catch (_: Exception) {}
    }

    private fun sendRaw(data: ByteArray) {
        val s = socket ?: return
        val t = target ?: return
        try { s.send(DatagramPacket(data, data.size, t)) } catch (e: Exception) {
            Log.w(TAG, "invio fallito: ${e.message}")
        }
    }

    /** Ogni secondo: (ri)apre il socket, fa il "hello" se serve, manda il ping e aggiorna lo stato. */
    private fun tick() {
        if (!running) return
        val now = SystemClock.elapsedRealtime()
        try {
            if (socket == null || target == null) {
                val addr = InetAddress.getByName(host)
                target = InetSocketAddress(addr, port)
                socket = DatagramSocket().apply { trafficClass = 0xB8 } // DSCP EF: priorità "voce" sul Wi-Fi
            }
        } catch (e: Exception) {
            status("wifi-down")
            return
        }
        if (now < blockedUntil) return
        if (key == null) {
            if (now - lastHello >= HELLO_MS) {
                lastHello = now
                sendRaw(JSONObject().put("t", "hello").put("pin", pin).toString().toByteArray())
            }
        } else {
            sendRaw(JSONObject().put("t", "ping").put("k", key).toString().toByteArray())
        }
        if (key != null && now - lastReply > TIMEOUT_MS) {
            status("wifi-down")
            key = null   // l'altro dispositivo potrebbe essere ripartito: rifacciamo "hello"
        } else if (key == null && lastReply == 0L && now - lastHello > TIMEOUT_MS) {
            status("wifi-down")
        }
    }

    private fun receiveLoop() {
        val buf = ByteArray(UdpProtocol.MAX_PACKET)
        while (running) {
            val s = socket
            if (s == null) { SystemClock.sleep(100); continue }
            try {
                val pkt = DatagramPacket(buf, buf.size)
                s.receive(pkt)
                if (pkt.address != target?.address) continue
                val j = JSONObject(String(pkt.data, 0, pkt.length))
                lastReply = SystemClock.elapsedRealtime()
                when (j.optString("t")) {
                    "ok" -> {
                        key = j.optString("k").ifEmpty { null }
                        if (key != null) status("wifi-ok")
                    }
                    "ack" -> pending.remove(j.optInt("n"))?.task?.cancel(false)
                    "pong" -> if (key != null) status("wifi-ok")
                    "track" -> if (key != null) onTrack(j)
                    "err" -> when (j.optString("msg")) {
                        "auth" -> key = null
                        "pin" -> { key = null; block("wifi-pin") }
                        "remote" -> { key = null; block("wifi-off") }
                        "locked" -> { key = null; block("wifi-locked") }
                    }
                }
            } catch (e: Exception) {
                if (!running) break
                SystemClock.sleep(50)   // socket chiuso o risposta non valida
            }
        }
    }

    /** Errore che non si risolve riprovando subito: aspetta 15 s. */
    private fun block(msg: String) {
        blockedUntil = SystemClock.elapsedRealtime() + 15_000
        status(msg)
    }

    @Synchronized
    private fun status(s: String) {
        if (s == lastStatus) return
        lastStatus = s
        Log.i(TAG, s)
        report(s)
    }

    private companion object {
        const val TAG = "PebbleMouseUdp"
        const val PING_MS = 1000L
        const val HELLO_MS = 2000L
        const val TIMEOUT_MS = 4000L
        const val RETRY_MS = 70L
        const val MAX_TRIES = 15
    }
}
