# BOX-3 iOS demo app

A SwiftUI app for showing the BOX-3 off from an iPhone: presence and sensors,
the camera, arrival alerts, and remote controls for the simulation or physical
L298N robot. The Remote screen and settings match Android 1.5, using native
SwiftUI cards and controls.
It is not on the App Store; it is sideloaded with a free Apple ID.

| Tab | What it does | Talks to |
| --- | --- | --- |
| Home | "Someone is here / Nobody here / Unknown", camera status, temperature (°C and °F) and humidity with the reading age, recent arrivals and departures, and a switch for the light on GPIO38 when the firmware has one. Polls every 3 s while visible. | `GET http://<box3>/status` (Basic auth `box3:<password>`), `POST /light/on` and `/light/off` |
| Camera | Take photo, Live (one photo after another, with frame counter and seconds per frame), Save to Photos, Share, pinch to zoom. | `GET http://<box3>/photo.jpg` |
| Alerts | Arrivals from the last 12 h, then new ones as they come in, with the photo when the BOX-3 sent one. A banner and a light haptic for each new arrival while the app is open. | `<ntfy server>/<topic>/json` |
| Remote | Auto / Remote control, D-pad and gamepad, manual speed level, controller state, camera distance estimate and wheel PWM. Physical mode adds motor-off Preview and per-label camera calibration; simulation retains Reset car. | `POST http://<bridge>/remote/cmd` or authenticated `POST http://<box3>:<motor port>/motor/remote` |

**Demo data** (in Settings) swaps every tab to built-in simulated data that
never touches the network, so a demo still works if the Wi-Fi fails on stage.
The Settings "Test connection" buttons always use the network.

## Requirements

- Xcode 16 or later (Swift 6 language mode), iOS 17 or later on the phone.
- [XcodeGen](https://github.com/yonaskolb/XcodeGen): `brew install xcodegen`.
  The Xcode project is generated from `project.yml` and is not checked in.
- No third-party packages.

## Build and test

```sh
cd ios
xcodegen
open BOX3Demo.xcodeproj            # or build from the command line:
xcodebuild -scheme BOX3Demo -destination 'platform=iOS Simulator,name=iPhone 16' build test
```

Use any installed simulator name (for example `iPhone 17` with Xcode 26).
Run `xcodegen` again after adding or removing files.

The production remote models, HTTP client and control loop can also be tested
with Swift 6 on Linux or macOS:

```sh
cd ios
swift test
```

This portable package tests the remote protocol and lifecycle, including physical
Auto/Preview heartbeats, STOP, calibration, failure recovery and serialized
requests. It does not build SwiftUI, GameController or Keychain; use the Xcode
build/test command above for the complete iPhone app and UI verification.

## Put it on your iPhone with a free Apple ID

1. In Xcode, open **Settings → Accounts** and add your Apple ID. It becomes a
   "Personal Team".
2. Select the **BOX3Demo** target → **Signing & Capabilities**, tick
   *Automatically manage signing* and pick your Personal Team. The team is left
   empty in `project.yml` on purpose. If Xcode says the bundle ID
   `com.yukaihuang.box3demo` is taken, change it to something unique.
3. Connect the iPhone by cable (or the same Wi-Fi once paired), choose it as the
   run destination and press **Run**.
4. On the iPhone, turn on **Settings → Privacy & Security → Developer Mode** when
   asked (the phone restarts).
5. The first launch is refused until you trust the developer: **Settings →
   General → VPN & Device Management →** your Apple ID → **Trust**.

Limits of a free Personal Team:

- **7 days.** The app stops opening a week after it was installed. Connect the
  phone and press Run again to re-sign it; settings are kept. Do this the day
  before a demo.
- **3 apps.** At most three sideloaded apps from free teams can be installed on
  the phone at once.
- **No push notifications.** Free teams cannot use Apple's push service, so the
  app adds no push entitlement (nor App Groups, iCloud or background modes).
  Push when the app is closed stays with the official **ntfy** app subscribed
  to the same topic. This app shows arrivals and local banners only while it is
  open.

## First launch

- The app opens on Settings. Type the BOX-3's IP address (there is no mDNS
  name) and its web password, or turn on Demo data.
- iOS asks **"BOX-3" would like to find and connect to devices on your local
  network**. Allow it, or the BOX-3 and the bridge cannot be reached. You can
  change it later under Settings → Privacy & Security → Local Network.
- The first visit to Alerts asks for notification permission (for banners
  while the app is open). Saving a photo asks for "Add Photos Only" access.

## Settings

| Setting | Example | Stored in |
| --- | --- | --- |
| BOX-3 address | `192.168.1.50` | UserDefaults |
| BOX-3 web password (user is always `box3`) | | Keychain |
| ntfy server | `https://ntfy.sh` | Keychain |
| ntfy topic (acts as a password) | | Keychain |
| Bridge address | `192.168.1.20:8765` | UserDefaults |
| Remote key | `4821` | UserDefaults |
| Drive physical L298N robot | Off by default | UserDefaults |
| Motor-control port | `50000` (editable, 1–65535) | UserDefaults |

Plain HTTP is allowed only for local-network addresses
(`NSAllowsLocalNetworking`). App Transport Security stays on for everything
else; ntfy.sh is HTTPS.

## Physical robot remote

Enable **Drive physical L298N robot** in Settings. Enter the BOX-3 address and
web password, and set **Motor-control port** to the firmware's port (50000 by
default). The bridge address/key are only needed for simulation mode. The
**Test motor connection (stops motors)** button sends an authenticated STOP;
it never starts manual motion or following. Demo data still runs locally, and
connection tests still use the network.

The Remote screen provides the same controls as Android:

- **Remote control**: hold the D-pad or gamepad directions. **Manual speed
  level** controls the current firmware's continuous 20 kHz PWM, with speed
  ramps and a bounded startup boost. The 20–100 slider maps to 65–100% running
  duty, rather than measured speed. Raise the wheels and start low for the first
  test. Releasing, STOP, leaving Remote, opening Settings or backgrounding sends
  a stop; the firmware independently stops after 500 ms without a fresh command.
- **Auto: follow**: uses camera box size to estimate distance, stopping around
  0.5 m and resuming beyond 0.6 m. Only an explicit selection starts following.
  The foreground Remote screen sends heartbeats; firmware stops after 1500 ms
  without one. Reconnecting never restarts Auto or restores held directions.
- **Camera calibration**: enter a **Known distance (m)** from 0.25 to 5 m, select
  **Preview (motors off)**, and keep the whole person/face/human box in frame.
  When ready, **Calibrate detected box** saves that label's scale on the BOX-3
  and stops Preview. Calibration never starts following; STOP or calibrate before
  choosing Auto. Physical mode hides simulation-only Reset car.

Telemetry shows the camera estimate, signed wheel PWM, command and readable
controller states. Missing measurements display a dash. A connected controller
uses D-pad/left stick, **B** to stop and **L1/R1** to change speed; after B, return
the stick to neutral before driving again. Physical manual mode has no camera
collision guard. Changing settings waits for STOP against the old endpoint
before replacing the services. Saving a port change does not require rebuilding
or reinstalling the app.

## The remote and the simulation

Start the bridge on the computer so the phone can reach it:

```sh
python simulation/bridge.py --host 0.0.0.0          # with the BOX-3 on USB
python simulation/bridge.py --host 0.0.0.0 --no-camera   # simulation Demo mode only
```

It prints the phone address and a 4-digit key; put both in Settings, and open
the simulation page on the computer. The app sends the held directions ten
times a second, exactly like `simulation/remote.html`. The simulation stops the
car if commands stop for 0.6 s, and the app also sends one explicit stop when
the Remote tab is left, the app goes to the background or a request fails.
After a failure it retries every 2 s (or press Retry). Directions are only sent
while the simulation page is open (telemetry younger than 1.5 s) and set to
Remote control.

## Notes for the live BOX-3

- The ESP32 web server keeps at most three sockets. The app uses one URL session
  for the BOX-3 limited to two connections, never doubles up status polls, and
  only polls while Home is on screen.
- A photo takes 3–4 s over I²C and only one can run at a time; the device answers
  503 with a reason while busy, which the Camera tab shows. Presence checks
  pause on the BOX-3 while Live runs.
- ntfy removes attachments after a few hours; older alerts show "Photo expired".

## Layout

```
ios/
  project.yml            XcodeGen spec (Info.plist keys live here)
  BOX3Demo/
    App/                 app entry, tab root, AppModel (settings → services → view models)
    Models/              Codable payloads, tolerant of null and missing keys
    Services/            BOX3Client, NtfyClient, BridgeClient, their Demo versions, Keychain
    ViewModels/          @Observable models, one per tab
    Views/               SwiftUI screens
  BOX3DemoTests/         decoding, HTTP status and remote-loop tests
```
