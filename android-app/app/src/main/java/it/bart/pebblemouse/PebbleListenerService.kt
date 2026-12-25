package it.bart.pebblemouse

import android.util.Log
import io.rebble.pebblekit2.client.BasePebbleListenerService
import io.rebble.pebblekit2.common.model.PebbleDictionaryItem
import io.rebble.pebblekit2.common.model.ReceiveResult
import io.rebble.pebblekit2.common.model.WatchIdentifier
import org.json.JSONObject
import java.util.UUID

/**
 * Riceve gli AppMessage dell'orologio
 * direttamente dall'app Pebble, senza passare da PebbleKit JS, e li passa a [Relay].
 * Serve "companionApp" nel .pbw (tools/add-companion.ps1).
 */
class PebbleListenerService : BasePebbleListenerService() {

    override suspend fun onMessageReceived(
        watchappUUID: UUID,
        data: Map<UInt, PebbleDictionaryItem>,
        watch: WatchIdentifier
    ): ReceiveResult {
        if (watchappUUID != APP_UUID) return ReceiveResult.Ack
        val cmd = (data[KEY_CMD]?.value as? String) ?: return ReceiveResult.Ack
        val j = JSONObject().put("t", cmd)
        when (cmd) {
            "mode" -> return ReceiveResult.Ack   // telefono <-> Wi-Fi: lo gestisce il JS
            "move" -> {
                j.put("dx", (data[KEY_DX]?.value as? Number)?.toInt() ?: 0)
                j.put("dy", (data[KEY_DY]?.value as? Number)?.toInt() ?: 0)
            }
            "scroll" -> j.put("dir", (data[KEY_DIR]?.value as? String) ?: "down")
            "media", "player" -> j.put("a", (data[KEY_DIR]?.value as? String) ?: "")
            "text" -> {
                val s = ((data[KEY_TEXT]?.value as? String) ?: "").take(1000)
                if (s.isEmpty()) return ReceiveResult.Ack
                j.put("s", s)
            }
        }
        if (cmd != "move") Log.d(TAG, "dall'orologio: $cmd")
        Relay.fromWatch(j)
        return ReceiveResult.Ack
    }

    override fun onAppOpened(watchappUUID: UUID, watch: WatchIdentifier) {
        if (watchappUUID == APP_UUID) Log.i(TAG, "app aperta sull'orologio")
    }

    override fun onAppClosed(watchappUUID: UUID, watch: WatchIdentifier) {
        if (watchappUUID != APP_UUID) return
        Log.i(TAG, "app chiusa sull'orologio")
        Relay.fromWatch(JSONObject().put("t", "player").put("a", "off"))
    }

    companion object {
        const val TAG = "PebbleMouseKit"
        val APP_UUID: UUID = UUID.fromString("4d42e3d9-f6ff-4e18-ae17-26e6776a4a02")
        // Numeri delle message key nel .pbw (ordine di messageKeys in package.json).
        val KEY_CMD = 10000u
        val KEY_DIR = 10001u
        val KEY_DX = 10002u
        val KEY_DY = 10003u
        val KEY_TEXT = 10005u
    }
}
