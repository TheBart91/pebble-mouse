package it.bart.pebblemouse

import android.content.Context
import android.content.SharedPreferences
import java.security.SecureRandom

/** Impostazioni salvate sul dispositivo. */
object Prefs {
    const val KEY_PORT = "port"
    const val KEY_PIN = "pin"
    const val KEY_SENS = "sensitivity"
    const val KEY_REMOTE = "allow_remote"
    const val KEY_ACCEL = "acceleration"
    const val KEY_EXTERNAL = "external_display"
    const val KEY_ALWAYS = "cursor_always_visible"

    const val DEFAULT_PORT = 8765
    const val DEFAULT_SENS = 1.5f
    const val MIN_SENS = 0.5f
    const val MAX_SENS = 4.0f

    private const val NAME = "pebble_mouse"
    private val random = SecureRandom()

    fun get(ctx: Context): SharedPreferences =
        ctx.applicationContext.getSharedPreferences(NAME, Context.MODE_PRIVATE)

    fun port(ctx: Context): Int = get(ctx).getInt(KEY_PORT, DEFAULT_PORT)

    fun sensitivity(ctx: Context): Float =
        get(ctx).getFloat(KEY_SENS, DEFAULT_SENS).coerceIn(MIN_SENS, MAX_SENS)

    /** Accelerazione del cursore: movimenti veloci vanno più lontano, lenti più precisi. */
    fun acceleration(ctx: Context): Boolean = get(ctx).getBoolean(KEY_ACCEL, true)

    /** Cursore sullo schermo esterno (Samsung DeX, monitor) quando è collegato. */
    fun externalDisplay(ctx: Context): Boolean = get(ctx).getBoolean(KEY_EXTERNAL, true)

    /** Cursore sempre visibile, invece di nasconderlo dopo 10 secondi senza movimento. */
    fun alwaysVisible(ctx: Context): Boolean = get(ctx).getBoolean(KEY_ALWAYS, false)

    /** false = modalità Locale: accetta solo connessioni dallo stesso dispositivo (127.0.0.1). */
    fun allowRemote(ctx: Context): Boolean = get(ctx).getBoolean(KEY_REMOTE, false)

    /** PIN a 6 cifre, generato al primo utilizzo. */
    fun pin(ctx: Context): String = get(ctx).getString(KEY_PIN, null) ?: newPin(ctx)

    fun newPin(ctx: Context): String {
        val pin = random.nextInt(1_000_000).toString().padStart(6, '0')
        get(ctx).edit().putString(KEY_PIN, pin).commit()
        return pin
    }
}
