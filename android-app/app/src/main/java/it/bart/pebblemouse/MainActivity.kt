package it.bart.pebblemouse

import android.app.Activity
import android.content.Intent
import android.content.res.ColorStateList
import android.net.Uri
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.provider.Settings
import android.view.Gravity
import android.view.View
import android.view.WindowInsets
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.SeekBar
import android.widget.Switch
import android.widget.TextView
import android.widget.Toast
import java.net.Inet4Address
import java.net.NetworkInterface
import kotlin.math.roundToInt

/**
 * Schermata principale: stato del servizio, PIN, modalità (solo da qui / anche
 * dalla rete), cursore, batteria e impostazioni avanzate. I colori seguono la
 * modalità chiara/scura del dispositivo (res/values e res/values-night).
 */
class MainActivity : Activity() {

    private val main = Handler(Looper.getMainLooper())
    private lateinit var statusCard: View
    private lateinit var statusIcon: TextView
    private lateinit var statusTitle: TextView
    private lateinit var statusDetail: TextView
    private lateinit var setupBox: View
    private lateinit var pinBoxes: LinearLayout
    private lateinit var segLocal: TextView
    private lateinit var segRemote: TextView
    private lateinit var modeHint: TextView
    private lateinit var ips: TextView
    private lateinit var portEdit: EditText
    private lateinit var sensLabel: TextView
    private lateinit var sens: SeekBar
    private lateinit var btnBattery: TextView
    private lateinit var btnAdvanced: TextView
    private lateinit var advancedBox: View

    private val statusListener: () -> Unit = { runOnUiThread { refresh() } }
    private val ticker = object : Runnable {
        override fun run() {
            refresh()
            main.postDelayed(this, 3000)
        }
    }

    private fun dp(v: Int) = (v * resources.displayMetrics.density).roundToInt()
    private fun color(id: Int) = getColor(id)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)

        val root = findViewById<View>(R.id.root)
        val pad = dp(16)
        root.setOnApplyWindowInsetsListener { v, insets ->
            val i = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout())
            v.setPadding(i.left + pad, i.top + pad, i.right + pad, i.bottom + pad)
            insets
        }
        // Tablet: pagina larga come su un telefono, centrata.
        if (resources.getBoolean(R.bool.wide)) {
            findViewById<View>(R.id.content).layoutParams =
                FrameLayout.LayoutParams(dp(520), FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.CENTER_HORIZONTAL)
        }

        statusCard = findViewById(R.id.statusCard)
        statusIcon = findViewById(R.id.statusIcon)
        statusTitle = findViewById(R.id.statusTitle)
        statusDetail = findViewById(R.id.status)
        setupBox = findViewById(R.id.setupBox)
        pinBoxes = findViewById(R.id.pinBoxes)
        segLocal = findViewById(R.id.segLocal)
        segRemote = findViewById(R.id.segRemote)
        modeHint = findViewById(R.id.modeHint)
        ips = findViewById(R.id.ips)
        portEdit = findViewById(R.id.port)
        sensLabel = findViewById(R.id.sensLabel)
        sens = findViewById(R.id.sens)
        btnBattery = findViewById(R.id.btnBattery)
        btnAdvanced = findViewById(R.id.btnAdvanced)
        advancedBox = findViewById(R.id.advancedBox)

        val openAccessibility = View.OnClickListener {
            startActivity(Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS))
        }
        val openAppInfo = View.OnClickListener {
            startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:$packageName")))
        }
        findViewById<View>(R.id.btnAccessibility).setOnClickListener(openAccessibility)
        findViewById<View>(R.id.btnAccessibility2).setOnClickListener(openAccessibility)
        findViewById<View>(R.id.btnAppInfo).setOnClickListener(openAppInfo)
        findViewById<View>(R.id.btnAppInfo2).setOnClickListener(openAppInfo)
        findViewById<View>(R.id.btnDonate).setOnClickListener { openUrl(URL_DONATE) }
        findViewById<View>(R.id.btnSource).setOnClickListener { openUrl(URL_SOURCE) }

        findViewById<View>(R.id.btnNewPin).setOnClickListener {
            Prefs.newPin(this)
            refresh()
        }

        segLocal.setOnClickListener { setRemote(false) }
        segRemote.setOnClickListener { setRemote(true) }

        portEdit.setText(Prefs.port(this).toString())
        findViewById<View>(R.id.btnPort).setOnClickListener {
            val p = portEdit.text.toString().toIntOrNull()
            if (p == null || p !in 1024..65535) {
                Toast.makeText(this, getString(R.string.port_invalid), Toast.LENGTH_SHORT).show()
            } else {
                Prefs.get(this).edit().putInt(Prefs.KEY_PORT, p).apply()
                Toast.makeText(this, getString(R.string.port_set, p), Toast.LENGTH_SHORT).show()
            }
        }

        // Slider 0..35 -> sensibilità 0.5..4.0
        sens.max = ((Prefs.MAX_SENS - Prefs.MIN_SENS) * 10).roundToInt()
        sens.progress = ((Prefs.sensitivity(this) - Prefs.MIN_SENS) * 10).roundToInt()
        updateSensLabel()
        // One UI ignora colorAccent per gli slider: arancione impostato a mano.
        ColorStateList.valueOf(color(R.color.accent)).let {
            sens.progressTintList = it
            sens.thumbTintList = it
        }
        sens.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(bar: SeekBar, progress: Int, fromUser: Boolean) {
                if (fromUser) {
                    Prefs.get(this@MainActivity).edit().putFloat(Prefs.KEY_SENS, sensFromProgress(progress)).apply()
                }
                updateSensLabel()
            }
            override fun onStartTrackingTouch(bar: SeekBar) {}
            override fun onStopTrackingTouch(bar: SeekBar) {}
        })

        findViewById<Switch>(R.id.accel).apply {
            isChecked = Prefs.acceleration(this@MainActivity)
            setOnCheckedChangeListener { _, checked ->
                Prefs.get(this@MainActivity).edit().putBoolean(Prefs.KEY_ACCEL, checked).apply()
            }
        }

        findViewById<Switch>(R.id.external).apply {
            isChecked = Prefs.externalDisplay(this@MainActivity)
            setOnCheckedChangeListener { _, checked ->
                Prefs.get(this@MainActivity).edit().putBoolean(Prefs.KEY_EXTERNAL, checked).apply()
            }
        }

        findViewById<Switch>(R.id.always).apply {
            isChecked = Prefs.alwaysVisible(this@MainActivity)
            setOnCheckedChangeListener { _, checked ->
                Prefs.get(this@MainActivity).edit().putBoolean(Prefs.KEY_ALWAYS, checked).apply()
            }
        }

        btnBattery.setOnClickListener {
            if (isIgnoringBattery()) {
                startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS))
            } else {
                startActivity(
                    Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:$packageName"))
                )
            }
        }

        findViewById<View>(R.id.btnTrack).setOnClickListener {
            startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS))
        }

        btnAdvanced.setOnClickListener {
            advancedBox.visibility = if (advancedBox.visibility == View.VISIBLE) View.GONE else View.VISIBLE
            updateAdvancedLabel()
        }
        updateAdvancedLabel()
    }

    override fun onResume() {
        super.onResume()
        ServiceStatus.addListener(statusListener)
        main.post(ticker)
    }

    override fun onPause() {
        ServiceStatus.removeListener(statusListener)
        main.removeCallbacks(ticker)
        super.onPause()
    }

    private fun setRemote(on: Boolean) {
        Prefs.get(this).edit().putBoolean(Prefs.KEY_REMOTE, on).apply()
        refresh()
    }

    private enum class Level { OK, WAIT, BAD }

    private fun refresh() {
        val s = ServiceStatus
        val port = Prefs.port(this)
        val remote = Prefs.allowRemote(this)

        // ---- stato
        val screen = if (s.display.isEmpty()) getString(R.string.screen_this) else getString(R.string.screen_external, s.display)
        val (level, title, detail) = when {
            !s.serviceOn -> Triple(Level.BAD, getString(R.string.st_off_title),
                getString(R.string.st_off_detail))
            s.lastError != null -> Triple(Level.BAD, getString(R.string.st_error_title), s.lastError ?: "")
            !s.listening -> Triple(Level.WAIT, getString(R.string.st_starting_title), getString(R.string.st_starting_detail, port))
            s.clients > 0 -> Triple(Level.OK, getString(R.string.st_connected_title),
                getString(R.string.st_cursor_on, screen) + (if (remote && s.lastClient != null && s.lastClient != "127.0.0.1") " · " + getString(R.string.st_from, s.lastClient) else "") + ".")
            else -> Triple(Level.OK, getString(R.string.st_ready_title),
                getString(R.string.st_ready_detail, screen))
        }
        val (bg, fg, ic, sym) = when (level) {
            Level.OK -> Quad(R.color.ok_bg, R.color.ok_fg, R.color.ok_icon, "✓")
            Level.WAIT -> Quad(R.color.warn_bg, R.color.warn_fg, R.color.warn_icon, "…")
            Level.BAD -> Quad(R.color.bad_bg, R.color.bad_fg, R.color.bad_icon, "!")
        }
        statusCard.backgroundTintList = ColorStateList.valueOf(color(bg))
        statusIcon.backgroundTintList = ColorStateList.valueOf(color(ic))
        statusIcon.text = sym
        statusTitle.text = title
        statusTitle.setTextColor(color(fg))
        statusDetail.text = detail
        statusDetail.setTextColor(color(fg))
        setupBox.visibility = if (s.serviceOn) View.GONE else View.VISIBLE

        // ---- PIN
        val pin = Prefs.pin(this)
        if (pinBoxes.tag != pin) {
            pinBoxes.tag = pin
            pinBoxes.removeAllViews()
            pin.forEach { ch ->
                pinBoxes.addView(TextView(this).apply {
                    text = ch.toString()
                    textSize = 24f
                    typeface = android.graphics.Typeface.MONOSPACE
                    setTextColor(color(R.color.text))
                    gravity = Gravity.CENTER
                    setBackgroundResource(R.drawable.bg_field)
                    layoutParams = LinearLayout.LayoutParams(dp(40), dp(50)).apply { marginEnd = dp(6) }
                })
            }
            pinBoxes.contentDescription = "PIN " + pin.toList().joinToString(" ")
        }

        // ---- modalità
        segLocal.isSelected = !remote
        segRemote.isSelected = remote
        if (remote) {
            val addrs = localAddresses()
            modeHint.text = getString(R.string.mode_remote_hint)
            ips.visibility = View.VISIBLE
            ips.text = if (addrs.isEmpty()) {
                getString(R.string.no_network)
            } else {
                addrs.joinToString("\n") { (name, ip) -> if (port == 8765) "$ip  ($name)" else "$ip:$port  ($name)" }
            }
        } else {
            modeHint.text = getString(R.string.mode_local_hint)
            ips.visibility = View.GONE
        }

        // ---- player
        findViewById<TextView>(R.id.btnTrack).text =
            getString(if (NowPlaying.allowed(this)) R.string.track_ok else R.string.track_allow)

        // ---- batteria
        btnBattery.text = getString(if (isIgnoringBattery()) R.string.battery_ok else R.string.battery_exclude)
        btnBattery.setTextColor(color(if (isIgnoringBattery()) R.color.text else R.color.accent_text))
    }

    private data class Quad(val bg: Int, val fg: Int, val icon: Int, val sym: String)

    private fun updateAdvancedLabel() {
        val open = advancedBox.visibility == View.VISIBLE
        btnAdvanced.text = getString(R.string.section_advanced) + if (open) "  ▴" else "  ▾"
    }

    private fun updateSensLabel() {
        sensLabel.text = "×%.1f".format(sensFromProgress(sens.progress))
    }

    private fun sensFromProgress(p: Int) = Prefs.MIN_SENS + p / 10f

    private fun openUrl(url: String) {
        try {
            startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url)))
        } catch (e: Exception) {
            Toast.makeText(this, url, Toast.LENGTH_LONG).show()
        }
    }

    private companion object {
        const val URL_DONATE = "https://ko-fi.com/thebart91"
        const val URL_SOURCE = "https://github.com/TheBart91/pebble-mouse"
    }

    private fun isIgnoringBattery(): Boolean =
        getSystemService(PowerManager::class.java)?.isIgnoringBatteryOptimizations(packageName) == true

    /**
     * Indirizzi IPv4 di Wi-Fi e hotspot, con un'etichetta comprensibile.
     * Le interfacce della rete mobile (rmnet...) e della VPN non servono e vengono nascoste.
     */
    private fun localAddresses(): List<Pair<String, String>> = try {
        NetworkInterface.getNetworkInterfaces()?.toList().orEmpty()
            .filter { it.isUp && !it.isLoopback }
            .mapNotNull { ni ->
                val label = when {
                    ni.name.startsWith("swlan") || ni.name.startsWith("ap") -> "hotspot"
                    ni.name.startsWith("wlan") -> "Wi-Fi"
                    ni.name.startsWith("eth") -> "cavo"
                    else -> return@mapNotNull null
                }
                ni.inetAddresses.toList().filterIsInstance<Inet4Address>()
                    .firstNotNullOfOrNull { it.hostAddress }
                    ?.let { label to it }
            }
    } catch (e: Exception) {
        emptyList()
    }
}
