package it.bart.pebblemouse

/**
 * Comandi via UDP (vedi PROTOCOL.md, sezione UDP).
 *
 * Ogni pacchetto è un oggetto JSON.
 *  - client → {"t":"hello","pin":"123456"}
 *    server → {"t":"ok","k":"<chiave di sessione>"} oppure {"t":"err","msg":"pin|remote|locked"}
 *  - client → {"k":"<chiave>","t":"move","dx":3,"dy":-1}            (nessuna conferma)
 *  - client → {"k":"<chiave>","n":17,"t":"tap"}                      (n > 0: conferma richiesta)
 *    server → {"t":"ack","n":17}                                    (duplicati scartati)
 *  - client → {"k":"<chiave>","t":"ping"}  server → {"t":"pong"}
 *  - chiave sconosciuta → {"t":"err","msg":"auth"}: il client rifà "hello".
 */
object UdpProtocol {
    const val MAX_PACKET = 4096
}
