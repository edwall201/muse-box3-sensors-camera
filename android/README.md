# BOX-3 Android app

Native Kotlin / Jetpack Compose companion to [the iOS app](../ios/README.md).
Supports Android **10 (API 29) and later**, with the same four tabs, connection
settings and offline demo mode. The Android project is independent of the ESP32
build; building or installing it does not flash either board.

| Tab | Features | Service |
| --- | --- | --- |
| Home | Presence, camera status, temperature in °C/°F, humidity, reading ages/staleness, arrival/departure history, optional light switch; polls every 3 seconds while visible and resumed | `GET /status`, `POST /light/on` and `/light/off` |
| Camera | Take photo, Live sequential captures, frame count/timing, pinch/pan, save to Pictures/BOX-3, Android share sheet | `GET /photo.jpg` |
| Alerts | Last 12 hours of ntfy messages, reconnecting foreground stream, attachment photos, unread badge, in-app banners and optional system notifications | `/<topic>/json` |
| Remote | Auto/Remote mode, multi-touch D-pad, gamepad, speed, controller/wheel telemetry and Reset car | `POST /remote/cmd` on the simulation bridge |

The colours, card layout, labels and workflow follow iOS, with Android Material
navigation and native permission, photo and sharing flows. Demo data runs all
four tabs locally without network access. Settings **Test connection** buttons
always contact the configured service, including when Demo data is enabled.

## Build

Open this `android/` directory in Android Studio and let Gradle sync. Install
Android SDK **Platform 35** and **Build-Tools 35.0.0** through SDK Manager. Use
JDK 17 or 21 (Android Studio's bundled JDK is suitable). This project pins AGP
8.9.2, Kotlin/Compose compiler 2.1.20, Gradle 8.12 and Compose BOM 2025.04.01.

For a terminal build, set `ANDROID_HOME` to your SDK installation, or create
an untracked `local.properties` in this directory with `sdk.dir=<SDK path>`.
This workspace's local file points to the WSL build SDK under `/tmp`; replace
that path if opening the project from Windows Android Studio. A Windows value
can use forward slashes, such as `sdk.dir=C:/Users/<you>/AppData/Local/Android/Sdk`.

Then run:

```sh
./gradlew :app:assembleDebug :app:testDebugUnitTest :app:lintDebug
```

On Windows PowerShell, use:

```powershell
.\gradlew.bat :app:assembleDebug :app:testDebugUnitTest :app:lintDebug
```

The development APK is `app/build/outputs/apk/debug/app-debug.apk`. It is signed
with the development machine's debug key and is suitable for sideloading, not
store publication. Release signing keys and credentials are not included.

## Install

Connect an Android phone with USB debugging enabled, then run:

```sh
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

Alternatively, copy the APK to the phone, open it, and allow installation from
that file manager/browser when Android asks. No Play Store account is required.
The application ID is `com.muse.box3` and the launcher name is **BOX-3**.

No phone is automatically selected or modified by the build. If several devices
are connected, use `adb -s <serial> install -r ...` to select one explicitly.

## First launch and settings

The app opens Settings until either a BOX-3 address is entered or **Demo data**
is enabled. Save settings to enter the main app.

| Setting | Example |
| --- | --- |
| BOX-3 address | `192.168.1.50` |
| BOX-3 web password | The password set with USB `>web_password=...`; username is always `box3` |
| ntfy server | `https://ntfy.sh` |
| ntfy topic | Exactly the topic configured on the BOX-3 |
| Bridge address | `192.168.1.20:8765` |
| Remote key | The key printed by `simulation/bridge.py`, preserving leading zeros |

The phone, BOX-3 and bridge must be reachable on the same network. COM10/COM12
are computer serial ports; they are not addresses the phone can connect to.
On the Android emulator, use `10.0.2.2:8765` to reach a bridge on the emulator's
host, or a reachable LAN address for a bridge running elsewhere. A bridge inside
WSL also needs Windows-to-WSL connectivity and firewall configuration.

The app permits HTTP only to private/loopback/link-local IP addresses, localhost,
and `.local` names. Use an IP address for the BOX-3, which does not advertise mDNS.
Public services require HTTPS. HTTP photos/passwords travel unencrypted on the
local network: use a trusted LAN. Redirects are rejected so the BOX-3's Basic
Authorization header cannot be forwarded to another server.

All saved settings are encrypted with AES-GCM using a non-exportable Android
Keystore key. Android backups are disabled. Clearing application data or
uninstalling removes settings; copying the preferences file to another device
will not make it readable there.

## Camera and alerts

A real photo takes about 3–4 seconds over the shared I²C bus. Live mode requests
one frame at a time, stops on error, and is cancelled when Camera is left or the
app is paused. Home polling also stops when its tab is hidden. At most two
BOX-3 requests can run concurrently. HTTP 401, missing features and HTTP 503 busy
responses are surfaced in the app.

Pinch to zoom and pan photos. Save uses Android's MediaStore scoped-storage API,
so no broad storage permission is required. Share grants temporary read access
to the selected JPEG through FileProvider; it does not expose settings.

The first visit to Alerts on Android 13+ asks for notification permission.
Declining still permits the in-app history and banners. The ntfy subscription
runs only while the activity is resumed; there is no background/foreground
service. For arrival notifications while this app is closed, use the official
ntfy app subscribed to the same topic, matching the iOS app's foreground scope.
History messages do not generate new-arrival notifications. Expired attachments
show an explanation instead of an empty image.

## Simulation remote

Run the existing bridge on your computer:

```sh
python simulation/bridge.py --host 0.0.0.0
# Or, for simulation-only demos without a connected camera:
python simulation/bridge.py --host 0.0.0.0 --no-camera
```

Open the simulation page in the computer's browser. Enter the printed phone
address and remote key in app Settings. Select **Remote control**, then hold
arrows; forward and a turn can be held simultaneously. A connected controller
supports D-pad/left stick, **B** to stop and **L1/R1** to adjust speed.

The loop sends commands about every 100 ms plus request time, with no overlapping
requests. Input changes wake it immediately. Driving requires telemetry younger
than 1.5 seconds and Remote mode. Failures clear inputs, send an empty stop and
retry every 2 seconds. Leaving the screen, opening Settings, pausing the app or
changing modes clears held directions; leaving/pausing also sends a best-effort
stop. The simulation's existing 0.6-second watchdog handles lost connections.

**Remote controls the browser simulation, not the L298N robot motors.** The
physical robot's `>follow_start`/`>follow_stop` commands currently exist only on
the BOX-3 USB console. This app does not add motor-control HTTP endpoints or
change any firmware.

## Tests and layout

JVM tests cover tolerant payload decoding, URL policy, Basic auth, light headers,
HTTP errors/redirect handling, ntfy history/streaming, request cancellation,
remote freshness, simultaneous directions, errors and lifecycle stops.

```text
app/src/main/java/com/muse/box3/
  MainActivity.kt       Android lifecycle, gamepad, arrival notifications
  AppModel.kt           observable state, polling/capture/alert orchestration
  PhotoActions.kt       scoped photo saving and sharing
  data/                 payloads, network services, Keystore store, offline demo
  remote/               serialized simulation command loop
  ui/                   Compose tabs, Settings, theme
app/src/test/           protocol and remote-loop tests
```
