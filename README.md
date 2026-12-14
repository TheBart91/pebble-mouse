# Pebble Mouse

**Use the touchscreen of your Pebble Time 2 as a trackpad for Android.**
Move the cursor, tap, long press, drag, scroll, go back, and even dictate text, from your wrist.
The cursor can appear on the phone paired with the watch, or on another Android device (tablet, second phone) on the same Wi-Fi network.

[Italiano](README.it.md) · [Support the project on Ko-fi](https://ko-fi.com/thebart91)

<p align="center"><img src="store/banner-720x320.png" alt="Pebble Mouse" width="540"></p>

## What you need

- A **Pebble Time 2** (touchscreen) with the Pebble app by Core Devices on an Android phone.
- **Android 11 or newer** on every device you want to control.
- Two pieces of software, both free:
  - the **watch app** Pebble Mouse (Pebble Appstore, or the `.pbw` file in [Releases](https://github.com/TheBart91/pebble-mouse/releases/latest));
  - the **Android app** Pebble Mouse (`.apk` in [Releases](https://github.com/TheBart91/pebble-mouse/releases/latest)), on the phone paired with the watch **and** on every other device you want to control.

## Setup

1. **Install the Android app** from the `.apk`: open it on the device and allow installing apps from your browser or file manager when asked.
2. **Turn on the service**: open Pebble Mouse → *Open accessibility settings* → *Installed apps* → *Pebble Mouse* → on.
   If the switch is greyed out ("Restricted setting"): back in the app tap *Open App info*, then the three dots at the top right → *Allow restricted settings*, and try again.
3. (Recommended) Tap *Exclude from battery optimization*.
4. **Install the watch app** and open its settings: Pebble app on the phone → Pebble Mouse → gear icon.
   - **This phone**: enter the 6-digit PIN shown by the Android app on the phone. It is always needed.
   - **On this phone** (Local): the cursor appears on the phone.
   - **Over Wi-Fi** (another device): in the Android app on that device choose *Also over Wi-Fi*, then enter here the IP address and PIN it shows.
5. The first time, the Pebble app asks to allow Pebble Mouse to use the **local network** and to talk to the Android app: allow both.

Open Pebble Mouse on the watch: a green dot next to the phone (or Wi-Fi) icon means you are connected.

## Controls

| On the watch | Action |
|---|---|
| Drag on the touchscreen | move the cursor |
| Short touch | tap |
| Hold still ~0.4 s (vibrates), then lift | long press |
| Hold still ~0.4 s (vibrates), then drag | press and drag (move icons, select text, sliders) |
| UP / DOWN | scroll up / down (keeps scrolling while held) |
| Finger on the touchscreen + UP / DOWN | scroll left / right |
| Finger on the touchscreen + SELECT | dictation: speak, confirm on the watch, and the text is typed into the active text field (a microphone appears in the button bar while your finger is down) |
| SELECT / twice / hold | tap / recent apps / Home |
| SELECT 3 times | tilt mode on/off: move the cursor by tilting your wrist |
| BACK / hold | back / exit the app |
| BACK twice | switch between phone and Wi-Fi device |
| UP + DOWN together | show the help (it also opens by itself the first time) |

These are the defaults. In the settings (*Buttons* → *Custom*) you can give every button and combination another action, except *hold BACK*, which always exits. There are also two free combinations: *3 touches* and *Finger + BACK*. Actions: click, long press, back, Home, recent apps, scroll in four directions, tilt, switch device, dictation, help, close the app, or nothing. The help on the watch follows your choices.

In the Android app you can set cursor speed and acceleration, keep the cursor always visible (otherwise it hides after 10 seconds without movement), and with a monitor connected (Samsung DeX) the cursor can move to the external screen.
In the watch app settings you can also choose the colors (phone background, device background, pressed pointer, text and icons), *Fast response* or *Battery saver*, vibration on or off (when switching device or tilt), and the language (automatic, English, Italian).

Tip: if the other device uses the phone's hotspot, prefer the **5 GHz** band: at 2.4 GHz Wi-Fi shares the radio with the watch's Bluetooth and the cursor is a little less responsive.

## Privacy and security

- Pebble Mouse uses Android's accessibility service only to draw the cursor, perform the gestures you make on the watch, and type dictated text into the focused field. It does not store or send screen content anywhere.
- Every connection needs the 6-digit PIN; after 5 wrong attempts the address is blocked for a minute.
- By default only the device itself is accepted; other devices are accepted only with *Also over Wi-Fi* turned on. Everything stays on your local network: no Internet servers are involved.
- Turning off the accessibility service turns everything off.

## How it works

```
Pebble (C app) --Bluetooth--> Pebble app on the phone --> Pebble Mouse Android app (PebbleKit Android 2)
                                                             |-- local: cursor on the phone
                                                             '-- Wi-Fi (UDP): Pebble Mouse on the other device
```
The PebbleKit JS part only tells the Android app where to send commands and shows the status on the watch. Details in [PROTOCOL.md](PROTOCOL.md) (in Italian).

## Building from source

- **Android app** (`android-app/`, Kotlin): JDK 17 and the Android SDK, then `gradlew assembleDebug` (or `assembleRelease`; release signing data is read from outside the project, see `app/build.gradle.kts`).
- **Watch app** (`pebble-app/`, C + PebbleKit JS): built with [CloudPebble](https://cloudpebble.repebble.com) or the Pebble SDK, platform `emery`. Message keys, in this order: `cmd`, `dir`, `dx`, `dy`, `status`, `text`, `target`, `theme` (the colors), `fast`, `conn`, `lang`, `vibe`, `keys` (the button actions).
  The `.pbw` must then declare the Android companion app (`companionApp` in `appinfo.json`), so that the Pebble app also delivers watch messages to it:
  `powershell -ExecutionPolicy Bypass -File tools\add-companion.ps1 -In <downloaded.pbw> -Out pebble-mouse.pbw`
- `tools/test-client.html`: a small web page to test the cursor from a PC without the watch (`adb forward tcp:8765 tcp:8765`, then connect to `127.0.0.1` with the PIN).

## Support

Pebble Mouse is free and open source. If you find it useful, you can [buy me a coffee on Ko-fi](https://ko-fi.com/thebart91) ☕.
Bugs and ideas: [GitHub issues](https://github.com/TheBart91/pebble-mouse/issues).

## License

[MIT](LICENSE). Pebble is a trademark of its respective owner; this is an independent project.

The "sent" animation shown after dictation comes from [pebble-examples/pdc-sequence](https://github.com/pebble-examples/pdc-sequence) (MIT, © 2015 Pebble Technology).
