# Pebble Mouse

**Use the touchscreen of your Pebble Time 2 as a trackpad for Android, Windows and Linux.**
Move the cursor, tap, long press, drag, scroll, go back, and even dictate text, from your wrist.
The cursor can appear on the phone paired with the watch, or on another device on the same Wi-Fi network: an Android tablet or second phone, a Windows PC, or a Linux PC.

[Italiano](README.it.md) · [Support the project on Ko-fi](https://ko-fi.com/thebart91)

<p align="center"><img src="store/banner-720x320.png" alt="Pebble Mouse" width="540"></p>

## What you need

- A **Pebble Time 2** (touchscreen) with the Pebble app by Core Devices on an Android phone.
- **Android 11 or newer** on the phone and on every Android device you want to control; **Windows 10 or 11** for a Windows PC; a recent **Linux** distribution (built and tested on Debian) for a Linux PC.
- The software, all free:
  - the **watch app** Pebble Mouse (Pebble Appstore, or the `.pbw` file in [Releases](https://github.com/TheBart91/pebble-mouse/releases/latest));
  - the **Android app** Pebble Mouse (`.apk` in [Releases](https://github.com/TheBart91/pebble-mouse/releases/latest)), on the phone paired with the watch **and** on every other Android device you want to control;
  - only to control a Windows PC: the **Windows program** `PebbleMouse-Windows.exe` in [Releases](https://github.com/TheBart91/pebble-mouse/releases/latest);
  - only to control a Linux PC: the **Linux package** `pebble-mouse_*.deb` in [Releases](https://github.com/TheBart91/pebble-mouse/releases/latest) (or built from source, see `linux-app/`).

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

## Windows PC

The PC works as the *Over Wi-Fi* device. The phone still needs the Android app, set up as above.

1. Download `PebbleMouse-Windows.exe` and open it: there is nothing to install. It is not digitally signed, so Windows may show "Windows protected your PC": choose *More info* → *Run anyway*.
2. When Windows asks, allow network access. If your Wi-Fi is set as a *Public* network in Windows, public networks must be allowed too.
3. In the watch app settings choose *Over Wi-Fi* and enter the IP address and PIN shown in the window. Phone and PC must be on the same network; a VPN can get in the way.

| Command | On Windows |
|---|---|
| tap / long press | left click / right click |
| press and drag | drag with the left button |
| scroll | mouse wheel |
| back | mouse "back" button (browser, folders) |
| Home / recent apps | Start menu / Task View |
| dictation | types into the active field |
| play/pause, tracks, volume | media keys of the keyboard |

Closing the window keeps the program running near the Windows clock; to quit, right click its icon → *Exit*. Speed, acceleration and *Start with Windows* are in the window.

Limits: the watch settings hold **one Wi-Fi device at a time**, so to go from a tablet to a PC you change the IP address and PIN there. Windows does not let the program click on windows that run as administrator.

## Linux PC

The PC works as the *Over Wi-Fi* device. The phone still needs the Android app, set up as above.

1. Install the `.deb`: `sudo apt install ./pebble-mouse_*.deb` (or build from source, see `linux-app/README.md`).
2. Make sure your user can access `/dev/uinput`: `sudo usermod -aG input "$USER"`, then log out and back in. The package installs a udev rule that allows the `input` group.
3. For the dictation to type Unicode text, install `wtype` (Wayland) or `xdotool` (X11). All other commands work without them.
4. Open a terminal and run `pebble-mouse`. The program prints the IP address, port and PIN to use.
5. In the watch app settings choose *Over Wi-Fi* and enter that IP address and PIN. Phone and PC must be on the same network; a VPN can get in the way.

| Command | On Linux |
|---|---|
| tap / long press | left click / right click |
| press and drag | drag with the left button |
| scroll | mouse wheel |
| back | mouse "back" button (browser, folders) |
| Home / recent apps | Super (Activities / overview) / Super+Tab |
| dictation | types into the active field (needs `wtype` or `xdotool`) |

Autostart with the session: `systemctl --user enable --now pebble-mouse.service`. Mouse speed, acceleration and port are in `~/.config/pebble-mouse/settings.txt`.

Limits: the watch settings hold one Wi-Fi device at a time. Events are injected via `/dev/uinput` (kernel level, works on X11 and Wayland); where that device is not reachable (e.g. Android with `proot-distro` and `termux-x11`), the program falls back to XTEST on the current X11 display.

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
| SELECT 3 times | music player |
| Finger on screen + BACK | tilt mode on/off: move the cursor by tilting your wrist |
| BACK / hold | back / exit the app |
| BACK twice | switch between phone and Wi-Fi device |
| UP + DOWN together | show the help (it also opens by itself the first time) |

These are the defaults. In the settings (*Buttons* → *Custom*) you can give every button and combination another action, except *hold BACK*, which always exits. There is also a free combination: *3 touches*. Actions: click, long press, back, Home, recent apps, scroll in four directions, tilt, switch device, dictation, help, close the app, play/pause, next or previous track, volume, or nothing. The help on the watch follows your choices.

**Music player.** Press *middle* 3 times and the mouse turns into a music player; to return to the mouse press Back, tap the small arrow at the top or slide your finger down. Tap the big icon to play or pause; press the time bar for a moment and drag it to move through the track (to cancel, move your finger up before lifting it): the music app must allow it. It works like the Pebble music app: *Up* / *Down* = previous / next track (hold them for the volume), *middle* = shows the volume buttons, press it twice (or hold it) to pause, once to play again. It controls the device you are using the mouse on. To see title, artist and time, give "notification access" to the Pebble Mouse app on that device (*Player on the watch* section): it is used only for music, and the controls work without it. On Windows no permission is needed.

**Gestures (experimental, off by default).** Turn them on with the switch in the *Gestures* section of the settings. They work while Pebble Mouse is open, each with an action of your choice:

- *Palm on the screen* (nothing by default): with the backlight on, rest the palm of your other hand on the watch. If the light is off, touch the screen first. It needs PebbleOS 4.48 or later.
- *Double and triple pinch* of thumb and index finger (tap and long press by default), with the hand that wears the watch. They use more battery, and a bump on the table can sometimes be taken for a gesture.

In the Android app you can set cursor speed and acceleration, keep the cursor always visible (otherwise it hides after 10 seconds without movement), and with a monitor connected (Samsung DeX) the cursor can move to the external screen.
In the watch app settings you can also choose the colors (phone background, device background, pressed pointer, text and icons), *Fast response* or *Battery saver*, vibration on or off (when switching device or tilt), and the language (automatic, English, Italian).

Tip: if the other device uses the phone's hotspot, prefer the **5 GHz** band: at 2.4 GHz Wi-Fi shares the radio with the watch's Bluetooth and the cursor is a little less responsive.

## Privacy and security

- Pebble Mouse uses Android's accessibility service only to draw the cursor, perform the gestures you make on the watch, and type dictated text into the focused field. It does not store or send screen content anywhere. The optional "notification access" is used only to read the current track (title, artist, time) for the watch: notifications are not read.
- Every connection needs the 6-digit PIN; after 5 wrong attempts the address is blocked for a minute.
- On Android, by default only the device itself is accepted; other devices are accepted only with *Also over Wi-Fi* turned on. The Windows and Linux programs accept connections with the right PIN while they are running. Everything stays on your local network: no Internet servers are involved.
- Turning off the accessibility service turns everything off.

## How it works

```
Pebble (C app) --Bluetooth--> Pebble app on the phone --> Pebble Mouse Android app (PebbleKit Android 2)
                                                             |-- local: cursor on the phone
                                                             '-- Wi-Fi (UDP): Pebble Mouse on the other device
```
The PebbleKit JS part only tells the Android app where to send commands and shows the status on the watch. On a Windows or Linux PC the native program receives the same Wi-Fi commands and moves the real mouse. Details in [PROTOCOL.md](PROTOCOL.md) (in Italian).

## Building from source

- **Android app** (`android-app/`, Kotlin): JDK 17 and the Android SDK, then `gradlew assembleDebug` (or `assembleRelease`; release signing data is read from outside the project, see `app/build.gradle.kts`).
- **Watch app** (`pebble-app/`, C + PebbleKit JS): built with [CloudPebble](https://cloudpebble.repebble.com) or the Pebble SDK, platform `emery`. Message keys, in this order: `cmd`, `dir`, `dx`, `dy`, `status`, `text`, `target`, `theme` (the colors), `fast`, `conn`, `lang`, `vibe`, `keys` (the button actions).
  The `.pbw` must then declare the Android companion app (`companionApp` in `appinfo.json`), so that the Pebble app also delivers watch messages to it:
  `powershell -ExecutionPolicy Bypass -File tools\add-companion.ps1 -In <downloaded.pbw> -Out pebble-mouse.pbw`
- **Windows program** (`windows-app/`, C#): `powershell -ExecutionPolicy Bypass -File windows-app\build.ps1` uses the compiler included in Windows; `windows-app\test.ps1` tests it with fake commands, without moving the mouse.
- **Linux program** (`linux-app/`, C): `sh linux-app/build.sh` compiles `linux-app/dist/pebble-mouse` with the C compiler in the base system and builds a `.deb` package next to it; `sh linux-app/test.sh` tests it with fake commands, without moving the mouse (`python3` from the base system drives the tests).
- `tools/test-client.html`: a small web page to test the cursor from a PC without the watch (`adb forward tcp:8765 tcp:8765`, then connect to `127.0.0.1` with the PIN).

## Support

Pebble Mouse is free and open source. If you find it useful, you can [buy me a coffee on Ko-fi](https://ko-fi.com/thebart91) ☕.
Bugs and ideas: [GitHub issues](https://github.com/TheBart91/pebble-mouse/issues).

## License

[MIT](LICENSE). Pebble is a trademark of its respective owner; this is an independent project.

The "sent" animation shown after dictation comes from [pebble-examples/pdc-sequence](https://github.com/pebble-examples/pdc-sequence) (MIT, © 2015 Pebble Technology).
