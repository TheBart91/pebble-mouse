package it.bart.pebblemouse

import java.util.concurrent.CopyOnWriteArrayList

/** Stato condiviso tra il servizio e la schermata principale (stesso processo). */
object ServiceStatus {
    @Volatile var serviceOn = false
    @Volatile var listening = false
    @Volatile var wsClients = 0
    @Volatile var udpClients = 0
    val clients: Int get() = wsClients + udpClients
    @Volatile var lastClient: String? = null
    @Volatile var lastError: String? = null
    /** Nome dello schermo esterno su cui sta il cursore; vuoto = schermo del dispositivo. */
    @Volatile var display: String = ""

    private val listeners = CopyOnWriteArrayList<() -> Unit>()

    fun addListener(l: () -> Unit) { listeners += l }
    fun removeListener(l: () -> Unit) { listeners -= l }

    /** Può essere chiamato da qualsiasi thread. */
    fun changed() { listeners.forEach { it() } }
}
