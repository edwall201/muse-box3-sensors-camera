# BOX-3 iOS demo app

A SwiftUI app for showing the BOX-3 off from an iPhone: presence and sensors,
the camera, arrival alerts, and a remote for the person-following simulation.
It is not on the App Store; it is sideloaded with a free Apple ID.

| Tab | What it does | Talks to |
| --- | --- | --- |
| Home | "Someone is here / Nobody here / Unknown", camera status, temperature (°C and °F) and humidity with the reading age, recent arrivals and departures, and a switch for the light on GPIO38 when the firmware has one. Polls every 3 s while visible. | `GET http://<box3>/status` (Basic auth `box3:<password>`), `POST /light/on` and `/light/off` |
| Camera | Take photo, Live (one photo after another, with frame counter and seconds per frame), Save to Photos, Share, pinch to zoom. | `GET http://<box3>/photo.jpg` |
| Alerts | Arrivals from the last 12 h, then new ones as they come in, with the photo when the BOX-3 sent one. A banner and a light haptic for each new arrival while the app is open. | `<ntfy server>/<topic>/json` |
| Remote | Auto / Remote control, a D-pad that takes forward and a turn at once, speed, controller state, distance to the person, wheel PWM, v and ω, Reset car. A connected game controller drives too. | `POST http://<bridge>/remote/cmd` |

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

Plain HTTP is allowed only for local-network addresses
(`NSAllowsLocalNetworking`). App Transport Security stays on for everything
else; ntfy.sh is HTTPS.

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
