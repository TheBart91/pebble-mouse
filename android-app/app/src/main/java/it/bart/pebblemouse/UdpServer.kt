package it.bart.pebblemouse

import android.os.SystemClock
import android.util.Log
import org.json.JSONObject
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.SocketAddress
import java.security.SecureRandom
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors

/**
 * Riceve i comandi via UDP sulla stessa porta del WebSocket
 * (protocollo in [UdpProtocol]). Stesse regole di sicurezza del [CommandServer]:
 * PIN obbligatorio, rete solo con "Anche dalla rete" attivo, blocco dopo 5 PIN sbagliati.
 */
class UdpServer(
    private val listenPort: Int,
    private val pin: String,
    private val allowRemote: Boolean,
    /** Player aperto o chiuso sull'orologio: (chi, aperto, come mandargli il brano). */
    private val onPlayer: (Any, Boolean, (JSONObject) -> Unit) -> Unit,
    private val onCommand: (JSONObject) -> Unit,
) {
    // Il brano arriva dal thread principale, dove Android vieta la rete.
    private val sender = Executors.newSingleThreadExecutor()

    private class Session(val addr: SocketAddress, var lastSeen: Long) {
        /** Ultimi numeri di comando visti, per scartare le ritrasmissioni. */
        val seen = LinkedHashSet<Int>()
    }

    private class Failure(var count: Int, val since: Long)

    private val sessions = ConcurrentHashMap<String, Session>()
    private val failures = ConcurrentHashMap<InetAddress, Failure>()
    private val random = SecureRandom()
    private val stats = CommandServer.LatencyStats()
    @Volatile private var socket: DatagramSocket? = null
    @Volatile private var running = false

    fun start() {
        running = true
        Thread({ loop() }, "udp-server").start()
    }

    fun stop() {
        running = false
        socket?.close()
        socket = null
        sender.shutdown()
        updateCount(0)
    }

    private fun loop() {
        val s = try {
            DatagramSocket(null).apply {
                reuseAddress = true
                bind(InetSocketAddress(listenPort))
                soTimeout = 1000
                trafficClass = 0xB8
            }
        } catch (e: Exception) {
            Log.w(TAG, "porta UDP $listenPort non disponibile: ${e.message}")
            return
        }
        socket = s
        Log.i(TAG, "in ascolto su UDP $listenPort")
        val buf = ByteArray(UdpProtocol.MAX_PACKET)
        while (running) {
            try {
                val pkt = DatagramPacket(buf, buf.size)
                s.receive(pkt)
                handle(s, pkt)
            } catch (_: java.net.SocketTimeoutException) {
            } catch (e: Exception) {
                if (!running) break
            }
            housekeeping()
        }
        try { s.close() } catch (_: Exception) {}
    }

    private fun reply(s: DatagramSocket, to: SocketAddress, msg: String) {
        val b = msg.toByteArray()
        try { s.send(DatagramPacket(b, b.size, to)) } catch (_: Exception) {}
    }

    private fun handle(s: DatagramSocket, pkt: DatagramPacket) {
        val addr = pkt.address
        val from = pkt.socketAddress
        val j = try { JSONObject(String(pkt.data, 0, pkt.length)) } catch (_: Exception) { return }
        val type = j.optString("t")
        val now = SystemClock.elapsedRealtime()

        if (type == "hello") {
            when {
                !addr.isLoopbackAddress && !allowRemote -> reply(s, from, ERR_REMOTE)
                isLocked(addr) -> reply(s, from, ERR_LOCKED)
                j.optString("pin") != pin -> { registerFailure(addr); reply(s, from, ERR_PIN) }
                else -> {
                    failures.remove(addr)
                    // Un solo client per indirizzo: un nuovo hello sostituisce il vecchio.
                    sessions.values.removeAll { it.addr == from }
                    val k = java.lang.Long.toHexString(random.nextLong())
                    sessions[k] = Session(from, now)
                    reply(s, from, "{\"t\":\"ok\",\"k\":\"$k\"}")
                    ServiceStatus.lastClient = addr.hostAddress
                    updateCount(sessions.size)
                    Log.i(TAG, "collegato ${addr.hostAddress}")
                }
            }
            return
        }

        val key = j.optString("k")
        val sess = sessions[key]
        if (sess == null || sess.addr != from) { reply(s, from, ERR_AUTH); return }
        sess.lastSeen = now

        val n = j.optInt("n", 0)
        if (n > 0) {
            reply(s, from, "{\"t\":\"ack\",\"n\":$n}")
            if (!sess.seen.add(n)) return   // ritrasmissione di un comando già eseguito
            if (sess.seen.size > 256) sess.seen.remove(sess.seen.first())
        }
        when (type) {
            "ping" -> reply(s, from, "{\"t\":\"pong\"}")
            "player" -> onPlayer(from, j.optString("a") == "on") { track ->
                try {
                    sender.execute { if (sessions[key] === sess) reply(s, from, track.toString()) }
                } catch (_: Exception) {}   // server già spento
            }
            "move" -> { stats.arrived(now); onCommand(j) }
            else -> onCommand(j)
        }
    }

    private var lastHousekeeping = 0L

    private fun housekeeping() {
        val now = SystemClock.elapsedRealtime()
        if (now - lastHousekeeping < 1000) return
        lastHousekeeping = now
        if (sessions.values.removeAll { now - it.lastSeen > SESSION_TIMEOUT_MS }) updateCount(sessions.size)
        stats.report()?.let { Log.i("PebbleMouseLat", "UDP $it") }
    }

    private fun updateCount(n: Int) {
        ServiceStatus.udpClients = n
        ServiceStatus.changed()
    }

    private fun isLocked(a: InetAddress): Boolean {
        val f = failures[a] ?: return false
        if (System.currentTimeMillis() - f.since > LOCK_MS) { failures.remove(a); return false }
        return f.count >= MAX_FAILURES
    }

    private fun registerFailure(a: InetAddress) {
        val now = System.currentTimeMillis()
        failures.compute(a) { _, f ->
            if (f == null || now - f.since > LOCK_MS) Failure(1, now) else f.apply { count++ }
        }
    }

    private companion object {
        const val TAG = "PebbleMouseUdp"
        const val SESSION_TIMEOUT_MS = 10_000L
        const val MAX_FAILURES = 5
        const val LOCK_MS = 60_000L
        const val ERR_REMOTE = "{\"t\":\"err\",\"msg\":\"remote\"}"
        const val ERR_LOCKED = "{\"t\":\"err\",\"msg\":\"locked\"}"
        const val ERR_PIN = "{\"t\":\"err\",\"msg\":\"pin\"}"
        const val ERR_AUTH = "{\"t\":\"err\",\"msg\":\"auth\"}"
    }
}
