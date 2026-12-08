# Muse BOX-3: Camera, Temperature/Humidity, Call Button and "Hey Muse"

Muse realtime voice on the ESP32-S3-BOX-3, with a DHT11 sensor, a Grove Vision AI V2 / OV5647 camera, an external call button and a "Hey Muse" wake word.

| Feature | Interface |
|---|---|
| Temperature, relative humidity | `sensors.read`; refreshed every 5 seconds, each reading includes its age |
| Photo capture | `camera.capture`; returns a 640 × 480 JPEG fetched from the Grove over I²C |
| On-camera detection | `camera.detect`; runs the AI model flashed on the Grove and returns labels, scores and box positions, no photo |
| Presence | Checks for people every 2 seconds with the Grove's model; someone arriving wakes the screen and starts a Muse call that says hello. `presence.read` says whether someone is there and since when |
| Phone push | Arrivals send a push to your phone through [ntfy](https://ntfy.sh), optionally with a photo |
| Web page | On the home network: a photo on demand, a near-live view, presence with recent arrivals and departures, and the sensor readings |
| Device guide | `device.guide`; hardware usage notes generated from the enabled features |
| Realtime voice | The Muse SDK's built-in calls |
| External button | GPIO41; press to start a call, press again to hang up |
| Wake word | Say "Hey Muse" on the home screen to start a call; on-device microWakeWord model, no wiring |

## Hardware and wiring

Disconnect USB power from both boards before wiring.

| Part | Part pin | BOX-3 pin |
|---|---|---|
| DHT11 | VCC | 3V3 |
| DHT11 | DATA / OUT / S | GPIO13, PMOD2 IO1 |
| DHT11 | GND | GND |
| Grove Vision AI V2 **XIAO expansion header** | D4 / SDA | GPIO39, PMOD1 IO3 |
| Grove Vision AI V2 **XIAO expansion header** | D5 / SCL | GPIO21, PMOD1 IO5 |
| Grove Vision AI V2 | GND | GND |
| Normally open button | Both contacts | GPIO41 (PMOD1 IO8) and GND |
| Light: LED through a 220–330 Ω resistor | Anode (long leg) side | GPIO38, PMOD1 IO7 |
| Light: LED | Cathode (short leg) | GND |
| Light: or a 3.3 V relay module | IN / S, VCC, GND | GPIO38 (PMOD1 IO7), 3V3, GND |

The OV5647 connects to the Grove Vision AI V2 with a CSI ribbon cable. The BOX-3 and the Grove are each powered over their own USB; do not connect their power pins together. Use the **3.3 V side** of the XIAO expansion header for the camera signals. Do not wire the 5 V-side signals of the Grove 4-pin connector directly to ESP32 GPIOs.

GPIO38 only signals the light: it can light an LED through a resistor or drive a relay module's input, never a lamp directly. Use a relay module that triggers from 3.3 V logic, and for a mains lamp only a ready-made, enclosed relay or switched outlet rated for it; never wire mains to the BOX-3 or touch exposed mains terminals.

If your DHT11 has no built-in pull-up resistor, add a 4.7–10 kΩ resistor between DATA and 3V3. GPIO13 is shared with the dock's SD interface; this profile does not use the SD card.

See the [BOX-3 guide](overlay/esp32/devices/esp32-s3-box-3.md) for the full hardware and usage notes.

## Build

Requires Python 3.10 or later, Git, and **ESP-IDF v6.0.3** installed and activated. Get an SDK token from your account settings on the Muse Gadgets site.

```sh
git clone https://github.com/edwall201/muse-box3-sensors-camera.git
cd muse-box3-sensors-camera
python3 scripts/prepare.py
```

`prepare.py` fetches the pinned Muse SDK version listed in `upstream.json`, applies the integration patch and copies `overlay/`. The resulting working directory is `.sdk/`.

Activate the ESP-IDF environment, then build; the token is entered with hidden input:

```sh
python3 scripts/build.py
```

For automated builds, you can pass the token in the `GADGET_SDK_TOKEN` environment variable instead. The token is stored in `.secrets/sdkconfig.token`, which Git ignores, and build output goes to the ignored `.sdk/`. Never commit generated firmware, sdkconfig files, NVS data or full flash backups.

To check that it compiles without setting a pairing token:

```sh
python3 scripts/build.py --compile-only
```

If `.sdk/` already exists from a different version of the project, the scripts stop before applying new changes. Preserve any changes of your own in it, move `.sdk/` elsewhere, and prepare again.

## Flash

Find the BOX-3's USB port first. Before replacing other firmware for the first time, save a full flash backup outside the project.

```sh
python -m serial.tools.list_ports -v
python3 scripts/flash.py --port /dev/cu.usbmodemXXXX
```

On Windows, use for example `--port COM7`. The script checks for the ESP32-S3's native USB device, then flashes with the layout produced by this build. A normal update over existing Muse firmware keeps NVS; when switching from other firmware, read the partition and pairing notes in the BOX-3 guide first.

After flashing, pair the BOX-3 in Muse and set up Wi-Fi. The camera and sensors are reached through device commands: in a text chat, you can first ask Muse to read `device.guide`, then call `sensors.read`, `camera.capture` or `camera.detect`.

## Verification

```sh
python3 scripts/check.py
```

This runs 55 host tests covering the button, wake word, sensor, camera, device registration, DMA memory, TLS reconnects and the chat connection. Build once first so ESP-IDF fetches the dependencies under test, such as cJSON.

`camera.detect` needs a model flashed to the Grove with SenseCraft AI. It was tested on hardware with a Grove Vision AI V2 (firmware 2025.01.02, Face Detection model): from the BOX-3 USB console, where a run takes about 0.35 s, from Muse text chat, and in a Muse voice call, where asking whether anyone is in front of the camera used `camera.detect`. Before the retry was added, about one run in ten failed on an I2C timeout; the next 20 runs all succeeded.

Verified on hardware: live DHT11 readings, the BOX-3 fetching a 640 × 480 JPEG over I²C, the server accepting the command registration, and use from Muse text chat and voice. Realtime voice on the service side still depends on the account and the Muse version.

The memory and connection update was also retested on the BOX-3: boot, command registration, fresh sensor readings, JPEG capture, and two voice-session reconnects. Calls with the actual microphone and speaker still need to be confirmed separately. Firmware builds pass for both the BOX-3 and the Waveshare S3 1.75C; the latter is compile-tested only.

USB diagnostic commands:

```text
>device_test
>camera_test
>camera_detect
>presence
>notify
>web
```

`device_test` reports the device identity and the current sensor cache; `camera_test` asynchronously returns one JPEG as Base64; `camera_detect` runs the Grove's model once and prints its results; `presence` prints the presence watch's state.

The Wi-Fi static TX buffer count is set to 4 to keep enough DMA memory for sending the command list. When checking logs, look for both `sent link.register` and `link.register acked`. A successful WebSocket connection alone does not confirm that the commands were delivered.

## Presence: greet whoever arrives

With a person or face model on the Grove, the BOX-3 notices when someone sits down in front of it. Every 2 seconds, outside calls, it runs the model once (about 0.35 s, no photo). Two of the last three checks with an object scoring 60 or more (`CONFIG_HOMEHUB_BOX3_PRESENCE_MIN_SCORE`) mean someone arrived; 30 seconds without one mean they left. With the Face Detection model, faces scored 83-88 in daylight but 50-77 in a dim room, so a higher threshold or two checks in a row noticed arrivals only after about a minute in the evening.

When someone arrives, the screen wakes. From an idle home screen, the BOX-3 then starts a Muse call, as the call button does, and Muse opens it with a hello. It does not call for whoever is already there when the BOX-3 starts, calls at most once every 30 minutes, and does nothing while a call is on, the menu is open, Muse is busy or not connected (offline, the tap would record a voice note instead). The call opens the microphone; to only wake the screen, build without `CONFIG_HOMEHUB_BOX3_PRESENCE_GREET`.

Ask Muse how long you have been at your desk, or when you left: `presence.read` answers from the latest checks, instantly. Muse's own `camera.detect` and `camera.capture` wait up to 5 seconds for a check in progress, so they do not fail as busy.

| | |
|---|---|
| Profile | `devices/sdkconfig.muse-espressif-box-3-presence`, included by `scripts/build.py` |
| Options | `CONFIG_HOMEHUB_BOX3_PRESENCE`, `CONFIG_HOMEHUB_BOX3_PRESENCE_MIN_SCORE` (60), `CONFIG_HOMEHUB_BOX3_PRESENCE_GREET`, `CONFIG_HOMEHUB_BOX3_PRESENCE_GREET_COOLDOWN_S` (1800, 30 minutes) |
| Log | `link.presence`: arrivals, leaving, and why a greeting call did not start |

Tested on the BOX-3 with the Face Detection model: leaving was noticed 30 s after the last sighting, and on returning, the greeting call was live about 1.5 s after the arrival. Within the cooldown, later arrivals did not call, and whoever was there at start-up did not trigger one. About one background check in ten to twenty timed out on I²C; a failed check changes nothing and the next one runs as usual.

### Phone push on arrivals

Arrivals can also reach your phone through [ntfy](https://ntfy.sh), a free push service with an app for Android and iPhone. In the app, subscribe to a topic name only you know; it works like a password, since anyone with the name can read the pushes. Then set the same name on the BOX-3 USB console:

```text
>notify_topic=<your topic>
>notify_test
```

The topic is kept in the BOX-3's NVS, not in the firmware or this repository, and survives reflashing. `>notify_topic=` with nothing after it turns pushes off; `>notify` shows the settings and the last result.

Each arrival sends one push, at most once a minute, and not for whoever is there at start-up. `>notify_photo=1` attaches a fresh photo; it is stored on the ntfy server for a few hours, where anyone with the topic can open it. `>notify_server=https://...` uses a self-hosted ntfy server instead of `https://ntfy.sh`. A push opens its own TLS connection, so it is skipped when memory is short of the 16 KB the Muse link keeps in reserve.

### Web page on the home network

The BOX-3 can serve a small page to a phone or computer on the same Wi-Fi: a photo on demand that Download saves with the time in its name, a near-live view, whether someone is there with the last ten arrivals and departures, and the temperature and humidity. Set a password on the USB console, then open the address `>web` prints and sign in as `box3`:

```text
>web_password=<8-64 characters, no spaces or ':'>
>web
@web {"running":true,"url":"http://192.168.1.50/","user":"box3"}
```

`GET /detect` returns one detection result as JSON for the person-following simulation's bridge (see [Without the USB cable](#without-the-usb-cable)). The password is kept in NVS; `>web_password=` with nothing after it turns the page off. A photo takes about 3-4 s over I²C, so Live shows one photo after another rather than video, and presence checks pause while it runs. There is no mDNS name, so give the BOX-3 a fixed address in your router to keep the bookmark working. The page is plain HTTP: the password and photos cross your network unencrypted, so use it only on a network you trust, and reach it from outside through a VPN to your home network rather than a port forward.

### Light

With the light wired to GPIO38, Muse gets two commands: `light.set` switches it on or off (ask "turn on the light") and `light.read` says whether it is on. The light starts off after every restart. The web page shows a **Turn on / Turn off** button, `GET /status` reports `"light": {"on": ...}`, and on the USB console:

```text
>light=on
@light {"ok":true,"on":true,"gpio":38}
>light=off
>light
```

Many relay modules switch on when their input is low. If yours does, the light is on when it should be off: set `CONFIG_HOMEHUB_BOX3_LIGHT_ACTIVE_LOW=y` in `overlay/esp32/devices/sdkconfig.muse-espressif-box-3-light` and rebuild.

## "Hey Muse" wake word

Say **"Hey Muse"** while the BOX-3 shows the home screen and it starts a call, the same as pressing the call button. Nothing needs to be wired: the wake word listens to the idle microphone audio the voice task already reads, so it pauses by itself during calls and voice notes, and while the hardware mute switch is on.

| Item | Value |
|---|---|
| Engine | [microWakeWord](https://github.com/kahrendt/microWakeWord) streaming model on TensorFlow Lite Micro (`espressif/esp-tflite-micro`) |
| Audio features | `esphome/esp-micro-speech-features`, the same 40-channel frontend microWakeWord trains with |
| Model | `overlay/esp32/main/wake_word_model.tflite`, 62 KB, trained with [`training/hey_muse_training.ipynb`](training/hey_muse_training.ipynb) |
| Memory | Model, 32 KB tensor arena and frontend in PSRAM; about 280 bytes of internal RAM. The internal heap's low-water mark stays at 18 KB, as without the wake word |
| Detection | Mean probability of the last five inferences above 0.98 (`CONFIG_HOMEHUB_BOX3_WAKE_WORD_CUTOFF=250`) |
| Profile | `devices/sdkconfig.muse-espressif-box-3-wakeword`, included by `scripts/build.py` |

The model's test after training (quantized streaming model, AUC 0.91):

| Cutoff | Missed wake words | False activations per hour |
|---|---|---|
| 0.99 | 6% | 1.7 |
| **0.98 (default)** | **4%** | **2.0** |

On the BOX-3, "Hey Muse" said in a room started calls with mean probabilities of 0.98 and 1.00, and a quiet room stayed below 0.20. The false activation rate above comes from the training test set; it has not been measured over hours of everyday use yet. If it triggers too often, raise the cutoff to 252–253 (0.99); if it misses, lower it toward 245.

The model was trained on synthetic speech and on background audio whose licenses only allow **personal, non-commercial use**, so the same applies to `wake_word_model.tflite`.

### Training the model

No ready-made "Hey Muse" model exists, so this one was trained for the project:

- **microWakeWord's public models** cover only "Okay Nabu", "Hey Jarvis", "Alexa" and "Hey Mycroft". "Hey Jarvis" ran on the BOX-3 first to prove the firmware side.
- **Espressif's ESP-SR WakeNet** ships fixed words such as "Hi ESP". A custom WakeNet word is a paid service from Espressif, and WakeNet also used more internal RAM than the BOX-3 can spare (see below).
- **microWakeWord can be trained for any word** from synthetic speech, with no recordings needed, and its models run in PSRAM.

[`training/hey_muse_training.ipynb`](training/hey_muse_training.ipynb) is microWakeWord's basic training notebook, adapted for "Hey Muse" and for the 2026 Colab environment. It ran on a free Google Colab GPU: 2,000 TTS samples of `hey_mews` (Piper, LibriTTS-R voices) mixed with room echoes, AudioSet and FMA, against microWakeWord's negative speech, dinner-party and no-speech features, for 10,000 steps. The best validation (step 7,500) reached 96.9% recall at cutoff 0.95. The notebook keeps its outputs, including the full training log.

To train a different word, change `target_word`, run the cells in order, and replace `wake_word_model.tflite` with the downloaded `stream_state_internal_quant.tflite`. Pick the cutoff from the test table printed at the end of training.

### Difficulties along the way

**On the device**

- **ESP-SR WakeNet came first and didn't fit.** Espressif's WakeNet ("Hi ESP") detected reliably, but it only offers fixed words, and its libraries took 18 KB of static internal RAM plus 6–21 KB more for the model. With it loaded the voice session could not connect, and later the control link dropped while idle. Moving its IRAM code to flash and its buffers to PSRAM brought it down to about 13 KB, which still left the device unstable. microWakeWord replaced it: custom words, and almost nothing in internal RAM once setup allocations are steered to PSRAM.
- **Small allocations land in internal RAM.** Allocations under `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL` (4 KB) go to internal RAM even with PSRAM available; the frontend and TensorFlow Lite Micro make many of them. Setup now runs with `heap_caps_malloc_extmem_enable(0)`, which cut its internal RAM use from 11.6 KB to 280 bytes.
- **A partial write scrambled the audio.** `xStreamBufferSend` can write only part of a chunk when the buffer is nearly full. An odd byte count shifted every later 16-bit sample by one byte, and the model heard -3 dBFS noise in a silent room. The firmware now writes whole chunks only.

**In Colab** (Python 3.13, November 2026)

- **The sample generator had changed.** `piper-phonemize-cross` has no Python 3.13 build, and `piper-sample-generator` v3 is now a pip package run as `python -m piper_sample_generator`; `generate_samples.py` no longer exists.
- **The pip package is incomplete.** It leaves out `piper_train`, which the `.pt` voice generator needs, so the notebook takes that folder from the GitHub repository and adds it to `PYTHONPATH`. The voice's `en_US-libritts_r-medium.pt.json` is also not in the release and comes from the repository's `models/` folder.
- **`datasets` 4.x changed how audio is returned.** It yields a torchcodec `AudioDecoder` instead of a `{"array", "path"}` dict, which breaks both the notebook and microWakeWord's own `clips.py`. The notebook pins `datasets>=3,<4` and needs a session restart afterwards.
- **AudioSet moved from `.tar` archives to parquet.** The old `bal_train09.tar` returns 404, and the new parquet metadata can only be read by `datasets` 4.x. The notebook reads `bal_train/09.parquet` directly with `pyarrow` and decodes each clip with `soundfile`.
- **Failed runs left empty folders.** The original download cell skips any folder that already exists, so empty folders from a failed attempt meant no background audio and an `AssertionError` in augmentation. The new cell refills empty folders.
- **`audiomentations` was pinned too old.** `piper-sample-generator` requires 0.33.0, which lacks the `AddColorNoise` microWakeWord uses. After generating the samples, upgrading to 0.43.1 and restarting fixes it; pip's conflict warning can be ignored.
- **Validation ran out of RAM.** At step 500 the first validation loads `validation_ambient` all at once: the dinner-party recordings split into a window every 100 ms, 116,022 windows or 3.8 GB of float32. Free Colab (about 12 GB) killed the process, which showed only as `^C`. Trimming each recording to fit 1 GB, and keeping the full set aside as `*_mmap_full`, let all 10,000 steps finish.

## Person-following simulation

The proposal's wheeled chassis has not arrived, so `simulation/` shows the person-following controller on a virtual chassis, driven by the BOX-3's real detections. Only the chassis is simulated: each `camera.detect` result travels over USB to the page, becomes a bearing and distance, goes through a heading and a distance PID loop, and ends as left and right wheel PWM duty for a differential-drive model. The page shows every stage of that signal path, the camera's boxes, a top view of the car keeping 1.0 m from the person (within the proposal's 1.5 m), and 30 s of distance and PWM telemetry, which **Download CSV** saves for the report.

With the BOX-3 on USB, start the bridge and open the page:

```sh
python simulation/bridge.py          # or --port COM3
# then open http://127.0.0.1:8765/
```

The bridge needs `pyserial`, finds the BOX-3's USB port by Espressif's vendor ID, and runs `>camera_detect` back to back, about twice a second (0.5 s per round trip), only while the page is open. Boxes scoring under 60, the firmware's presence threshold, are ignored. Presence checks share the camera meanwhile, so a greeting may wait until the page is closed.

### Without the USB cable

For a demo where the BOX-3 only has power, the bridge can fetch the detections over Wi-Fi from the web page instead. Set the web password first (see [Web page on the home network](#web-page-on-the-home-network)), then give the bridge the BOX-3's address:

```sh
python simulation/bridge.py --box3 192.168.1.50 --host 0.0.0.0 --key 4821
# BOX-3 web password: (hidden; or set BOX3_PASSWORD)
```

The bridge signs in as `box3` and calls `GET /detect` back to back while the page is open, the same result `>camera_detect` prints on the console; pyserial is not needed. The page then shows the source as `BOX-3 camera.detect over Wi-Fi 192.168.1.50`. A wrong password or an unreachable BOX-3 shows as **Live unavailable** with the reason, and the bridge keeps retrying. A detection waits for a presence check that holds the camera, and none runs while a photo is being taken.

Distance comes from the width of the face box: sit 1.0 m from the camera and press **Calibrate distance at 1.0 m** once (double-click it to reset). On the chassis the VL53L0X time-of-flight sensor would measure it instead. The BOX-3 stays on the desk, so the camera places the person in the room and the virtual car starts at the camera and follows that position. **Flip left/right** mirrors the boxes if the car turns the wrong way.

Without the BOX-3, open `simulation/index.html` directly, or pick **Demo**: drag on the map to move the person, or tick **Person walks by itself**. The page turns the person's position into the same detection boxes, at the BOX-3's measured rate and delay, and the controller sees only those.

**Remote control** switches the car from following to manual driving: hold W A S D or the arrow keys, or the on-screen pad (touch works, and several buttons can be held at once); Space or ■ stops, and the speed slider scales the commands. They go through the same slew limits, differential-drive mix and PWM stage as the follow controller, so the signal path, the telemetry and the CSV (column `drive`) show them the same way. The car stops as soon as nothing is held or the page loses focus, and driving forward is blocked while a tracked person is within 0.5 m in front (`GUARD`). Detections keep running meanwhile. **Auto: follow person** hands control back to the PID loops.

A phone can be the remote control while the page runs on the computer or projector. Start the bridge so the home network can reach it, then open the address it prints on a phone on the same Wi-Fi (the page also shows it under Remote control):

```sh
python simulation/bridge.py --host 0.0.0.0            # with the BOX-3
python simulation/bridge.py --host 0.0.0.0 --no-camera   # Demo mode, no BOX-3
# bridge: phone remote: http://192.168.1.20:8765/remote?key=4821
```

The phone page has the same pad, the Auto/Remote switch, speed and **Reset car**, and shows the controller state, the distance to the person and both wheels' PWM. It sends the held directions ten times a second; if they stop for 0.6 s (the page is closed, the screen locks or the Wi-Fi drops), the car stops and the log says so. Commands need the 4-digit key in the address, which is new each time the bridge starts unless you pass `--key`. With `qrcode` installed (`python -m pip install qrcode`), the bridge also prints the address as a QR code. The bridge serves plain HTTP: use it only on a network you trust.

## Memory and connection fixes

The following upstream fixes are applied on top of the pinned SDK version; the source commit is recorded in `upstream.json`:

- [#468](https://github.com/facebookincubator/muse-gadget-sdk/pull/468): the control and voice WebSockets each keep one RAM-only, server-bound TLS session to try resuming on reconnect.
- [#475](https://github.com/facebookincubator/muse-gadget-sdk/pull/475): the control connection keeps its cache when it fails at the DNS/TCP stage; a failed TLS handshake or verification clears it.
- [#481](https://github.com/facebookincubator/muse-gadget-sdk/pull/481): oversized WebSocket control frames are rejected; if the chat stream buffer cannot be allocated, it is fully cleaned up and does not start.
- [#491](https://github.com/facebookincubator/muse-gadget-sdk/pull/491): the 64 KB DMA reserve moves to a separate firmware-managed heap, so ESP-IDF v6.0.3's general `malloc()` cannot consume it.

This profile uses `CONFIG_HOMEHUB_DMA_RESERVE_KB=64` and `CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=0`; the build check rejects enabling both reserves at once. TLS resumption still performs normal certificate verification, and falls back to a full handshake when the server declines to resume.

If you have an older `.sdk/`, preserve your local changes first, move the folder outside the project, and run `prepare.py` and `build.py` to generate fresh settings. An old `sdkconfig` may enable both DMA reserves and cannot be reused as is.

## Project layout and license

- `overlay/`: BOX-3 feature code, configuration, tests and the hardware guide.
- `patches/sdk-integration.patch`: integration changes for the pinned SDK version.
- `scripts/`: prepare, build, flash and check tools.
- `simulation/`: the person-following simulation page, its phone remote and the USB bridge.
- `training/`: the Colab notebook that trained the "Hey Muse" model.
- `upstream.json`: the Muse SDK source, version and ESP-IDF version.

This project is licensed under Apache-2.0 and is based on a pinned version of the [Muse Gadget SDK](https://github.com/facebookincubator/muse-gadget-sdk). See [LICENSE](LICENSE) and [NOTICE](NOTICE) for the original license and dependency information.

## Android companion app

The native Android app in [`android/`](android/README.md) mirrors the iOS app's
Home, Camera, Alerts and simulation Remote tabs, including offline demo data.
See its README for APK build/install instructions and connection settings.
It uses the existing web console and simulation bridge; it does not flash the
boards or expose physical motor controls over the network.
