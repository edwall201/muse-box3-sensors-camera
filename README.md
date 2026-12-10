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
| L298N motor test | `>motor_test`: forward 1 second, backward 1 second, then stop; brushed DC motor groups on channels A/B |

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

This runs host tests covering the button, wake word, sensors (including VL53L0X distance readings), camera, device registration, DMA memory, TLS reconnects and the chat connection. Build once first so ESP-IDF fetches the dependencies under test, such as cJSON.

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

## VL53L0X distance reading

A VL53L0X sharing the camera's I²C bus can be read on demand from the BOX-3
USB console. Its SDA/SCL lines must connect to the same bus as the Grove:
GPIO39 SDA and GPIO21 SCL, on the 3.3 V side, with a shared ground and
appropriate sensor power. A connector on the Grove only acts as a wiring
junction if it exposes that same bus; no Grove firmware forwarding is used.
The VL53L0X uses 7-bit address `0x29`, alongside the Grove at `0x62`.

With the Grove camera profile enabled, run:

```text
>distance_read
@distance {"ok":true,"distance_mm":1000}
```

Each command takes a fresh single-shot measurement. The first read also
initializes the sensor, loads its factory SPAD settings, and performs reference
calibration. The read waits up to 5 seconds for a camera operation, and sensor
polling has a 250 ms timeout per stage. Camera/presence and distance operations
are serialized on the shared bus. There is no background distance polling.

Failures return `"ok":false`, `"distance_mm":null`, and an `"error"` message.
Missing sensors, transport failures, timeouts, and hardware-invalid or sentinel
ranges are not reported as a zero-distance success. The next request retries
initialization after a failure. This is a basic range reading, not person
identification or a complete measurement-quality assessment.

Firmware callers can use `distance_sensor_read(uint16_t *distance_mm)` from
`main/distance_sensor.h`; only use the millimetre value when it returns `ESP_OK`.

## L298N motor direction test

### Android manual control

In the Android app's Settings, enable **Drive physical L298N robot**, using
the BOX-3 address and web password, then save. The Remote tab now controls
the physical chassis directly; disabling this setting restores the simulation
remote. No PC bridge or remote key is needed for physical control.

For the first test, raise the wheels and close the simulation's Live page and
any other photo/detection polling. Tap **Test motor connection (stops motors)**,
then hold an arrow in Remote. Forward/reverse drive both sides; left/right
pivot in place; forward plus a turn drives the outside side. Channel A is
the left side, with the existing channel-B polarity inversion preserved.
STOP, releasing the controls, leaving Remote, or backgrounding the app sends
a stop. Independently, the motor task stops if no fresh manual direction command
arrives for **500 ms**. A timed-out session rejects motion until a stop is received;
the app clears held inputs on failures and requires another press after reconnecting.

Manual driving uses continuous **20 kHz PWM**, maintained by a **20 ms** motor
loop between the app's direction refreshes. The **Manual speed level** slider
maps 20–100 to 65–100% running duty so low settings retain starting torque;
it is not measured wheel speed. Starting gets a bounded 100 ms full-duty boost,
then duty changes slew at 100 percentage points per second. Changing direction
ramps both sides to zero and leaves both bridges disabled for 20 ms before
switching polarity. Releasing, STOP, faults and the command timeout bypass the ramp.
Older APKs also work; their former pulse-length slider now controls this speed level.
It does not use person detection or distance to prevent manual collisions.
Motor testing, following, and manual driving share exclusive motor ownership.
In the physical Remote tab, **Auto: follow** explicitly starts the camera-only
controller. **Remote control** or **STOP** ends following before manual driving.
Auto holds at 500 mm and resumes beyond 600 mm. Keep the Remote screen open:
the app sends heartbeats, and the robot stops following if none arrive for
1500 ms. Manual PWM has a 500 ms command timeout; automatic PWM has its
own 1500 ms camera/app watchdog checked every 20 ms. Following
never starts at boot, on reconnect, or merely by opening Remote.

Firmware provides authenticated `POST /motor/remote` on **port 50000**, with
`X-BOX3: 1` and JSON
such as `{"dirs":["up"],"speed":60}`. Use `"down"`, `"left"`, or `"right"`
for other directions and an empty `dirs` array to stop in manual mode. Send
`{"dirs":[],"action":"stop"}` to stop either controller. The existing BOX-3
HTTP Basic credentials are required. Simulation `/remote/cmd` continues to
control only the browser simulation.
Motor requests run on a separate HTTP task from port-80 photos/detections, so
slow camera replies cannot block motor heartbeats. The updated app selects
port 50000 by default; keep the normal BOX-3 address in Settings. The saved
**Motor-control port** field accepts 1–65535 and is used by connection tests
and driving. If the firmware's motor port changes later, edit this field
without reinstalling the app.

`overlay/esp32/main/l298n_motor.c` controls **two-wire brushed DC motor groups**
on L298N channels A and B together. For a four-wheel chassis, connect each
side's two motors in parallel across that side's output pair, subject to the
combined motor current and driver thermal limits. Both bridges initialize
disabled. A separate FreeRTOS worker runs one test per request, keeping the camera, Muse
and console tasks responsive:

1. Both sides forward at full enable for 1 second.
2. Disable both bridges for 100 ms before changing direction.
3. Both sides backward at full enable for 1 second.
4. Disable both bridges and leave them off until the next request.

This is an open-loop direction test, not person-following or speed control.
The disabled interval is a reversal pause, not a guarantee that motor current
or mechanical motion has completely stopped. ENA low is a coast stop, as
specified in the [L298 datasheet](https://www.st.com/resource/en/datasheet/l298.pdf).

With all power disconnected, wire the following default assignment:

| L298N connection | Connection |
|---|---|
| IN1 | BOX-3 GPIO10, PMOD2 IO5 |
| IN2 | BOX-3 GPIO11, PMOD2 IO7 |
| ENA | BOX-3 GPIO12, PMOD2 IO3; **remove the ENA jumper** |
| IN3 | BOX-3 GPIO9, PMOD2 IO2 |
| IN4 | BOX-3 GPIO14, PMOD2 IO6 |
| ENB | BOX-3 GPIO42, PMOD1 IO1; **remove the ENB jumper** |
| OUT1 / OUT2 | Left-side motor pair, connected in parallel across these terminals |
| OUT3 / OUT4 | Right-side motor pair, connected in parallel across these terminals |
| GND | BOX-3 GND and motor-supply GND |
| Motor power input | An external supply suitable for the motor and driver module |

Fit a 10 kΩ pull-down from each enable (ENA and ENB) to GND to keep both
bridges disabled while the ESP32 resets. These enable jumpers are separate
from a module's 5V regulator jumper; configure logic power according to your
module's instructions. Never connect
the motor power rail or 5 V to a BOX-3 GPIO, and do not power the motor from
BOX-3 3V3. Keep the BOX-3 on its normal USB supply with a common ground.
These pins cannot also serve the dock SD card. This driver does not replace
the three-phase driver needed by the old robot's brushless wheel motors.

From the USB console:

```text
>motor
>motor_test
>motor_stop
```

`motor` reports readiness, busy state, channel count and all configured pins.
`motor_test` starts one sequence asynchronously; overlapping requests are rejected. Completion
prints `@motor {"ok":true,"state":"stopped"}`. `motor_stop` interrupts the
worker's wait and disables both bridges; completion reports `cancelled`.
A GPIO failure on either side attempts to disable both bridges and all
direction inputs, then reports an error. All direction inputs are set while
both bridges are disabled, before either side is enabled.
Physical forward/backward depends on motor-lead orientation. If the right side
turns opposite to the left, correct its motor wiring with power disconnected
or set `CONFIG_HOMEHUB_BOX3_L298N_INVERT_B=y` and rebuild.

Pin configuration lives in
`overlay/esp32/devices/sdkconfig.muse-espressif-box-3-l298n`. The permitted
free GPIOs are 9, 10, 11, 12 and 14 on PMOD2, plus 42 on PMOD1 IO1. All six
signals must use distinct pins. GPIO13 is reserved for the DHT11. Initialization
rejects conflicting or unsupported pins before configuring any pins. For an
A-only setup, disable `CONFIG_HOMEHUB_BOX3_L298N_CHANNEL_B` and rebuild; the
original three-pin wiring still works in that mode.

For a single automatic test after **each boot**, set
`CONFIG_HOMEHUB_BOX3_L298N_TEST_ON_BOOT=y` in that profile and rebuild from a
fresh generated configuration. It defaults off for command-driven testing.
Firmware callers can use `l298n_motor_test_start()` and
`l298n_motor_test_stop()` from `l298n_motor.h`; neither blocks for the test.

## Person following on the L298N chassis

`overlay/esp32/main/person_follow.c` runs the camera → steering → motor loop
on the BOX-3. Mount the Grove camera on the robot, facing forward. Steering
and distance both come from the detected box; the VL53L0X is not read by the
follower. No browser, bridge or cloud is
required. Android control uses Wi-Fi; the USB-started controller also works
without Wi-Fi. This uses the existing L298N pins and
Channel B polarity correction.

Following is **off after every reset**. The build includes
`CONFIG_HOMEHUB_BOX3_PERSON_FOLLOW=y`. Select **Auto: follow** in the Android
physical Remote screen, or use these USB commands for standalone following:

```text
>follow_start
>follow
>follow_stop
```

`>follow` returns `@follow` JSON: enabled/running, controller state, most recent
`distance_mm` and `x_percent`, stop/resume distances, and wheel/camera mapping.
`distance_mm:0` and `x_percent:-1` mean no valid current reading. These are the
last completed check, not continuously updated telemetry; read them alongside
the state. `running` can remain true while a cancelled sensor request finishes;
the motors stop independently. `>motor_stop` also cancels following immediately.
The existing `>motor_test` is rejected while following owns the motors. Stopping
releases motor ownership independently of an in-flight sensor request; a new
follower waits for the old sensor task to finish. Photos and external detection
requests return a busy response while that task owns the camera.

On the authenticated motor endpoint, `{"dirs":[],"drive":"auto"}` explicitly
starts a network-controlled follower. Send `{"dirs":[],"action":"heartbeat"}`
at intervals shorter than 1500 ms while controlling it. Empty status polls do
not renew this lease, and late heartbeats cannot restart it. `drive:"remote"`
or `action:"stop"` cancels following. Android sends the stop on network errors,
STOP, leaving Remote, and backgrounding; reconnecting requires another explicit
Auto selection. USB `>follow_start` is standalone and has no app lease.

The controller selects the highest-scoring bounding box labelled `person`,
`face` or `human` (case insensitive), at score **60 or higher**. It requires
normalized frame coordinates (`units:"fraction"`) and rejects classification-only
models or unknown pixel dimensions. Confirm the installed Grove model with
`>camera_detect`. For a model whose verified person class has a different label,
stop following and set the exact label, for example `>follow_label=class 0`.
Only do this after checking what that class represents; `>follow_label=` restores
the default labels. This selects a detection, not a particular person's identity;
it may switch targets when multiple people are visible.

The horizontal box centre determines proportional steering, with a deadband
within 4% of the centre. Turning slows the inside wheel group; at the strongest
turn it stops that side. **Channel A is assumed to drive the left side**,
viewed from behind facing forward. While following is stopped:

```text
>follow_a_left=0
>follow_mirror=1
```

Use the first only if A actually drives the right side; `=1` restores A-left.
Use the second only for a horizontally mirrored camera; `=0` restores normal
camera coordinates. These settings and the label override are RAM-only and
reset on reboot. Confirm steering with raised wheels before a floor test.

The camera's estimated distance gates all motion, including turns:

- **At or below 500 mm:** stop. Resume only at **600 mm or farther**.
- **500–600 mm:** retain the distance hold state to avoid oscillation.
- **Missing person, invalid camera estimate, horizontal box clipping, an
  estimated distance over 5 m, or a camera check taking over 2 seconds:**
  remain stopped. Require two consecutive acceptable checks before moving.

Automatic following uses **continuous 20 kHz hardware PWM** on ENA/ENB, with
LEDC timer 2 and channels 6/7; the LCD keeps timer 1/channel 1. A dedicated
motor loop runs every **20 ms**, independently of camera/I²C requests. The
camera task publishes the latest accepted target and does not stop the motors
merely to read another frame.

Forward goals range from **65% near the hold band to 85% farther away**, with
proportional left/right steering and a 50% floor for a moving inside wheel.
Each stopped wheel gets a **100 ms full-duty startup boost**, then slews toward
its goal at up to **100 percentage points per second**. Camera refreshes do not
extend the boost. A zero goal stops that wheel immediately. These are initial
open-loop settings to overcome starting friction, not calibrated wheel speeds;
verify movement with the wheels raised before testing on the floor.
Known stop/hold/error conditions bypass the ramp and disable both bridges.
Independently, the motor task stops PWM if camera goals become older than
**1500 ms** or an app-controlled session loses its heartbeat for **1500 ms**,
even if the camera task is blocked. Fresh targets must be confirmed again
after a stale gap. Automatic reversing and search turns remain disabled.
The manual remote has its own 500 ms command watchdog. The one-shot direction
test retains its one-second forward/backward timing.
The existing Android app works unchanged and now shows automatic PWM telemetry.

Distance uses the simulation's formula, `distance_m = K / normalized_box_width`,
with a 54-degree horizontal field of view and default widths of 0.15 m for
`face` and 0.45 m for `person`/`human`. These are estimates: pose, clothing,
body size and model framing affect them. Horizontal clipping stops tracking;
top/bottom cropping can still be tracked, but cannot be used for calibration.

In Android Remote, enter **Known distance**, select **Preview (motors off)**,
stand at that measured distance with the entire detected box inside the image,
then select **Calibrate detected box**. Use 0.25–5 m; stand farther back for
full body boxes. Preview uses the same detections and app heartbeat but never
issues a motor pulse. Calibration stops Preview, saves `K = width × distance`
for that label in BOX-3 NVS, and leaves following off. Face, person and human
scales are separate and survive reboot. Recalibrate after changing models or
framing. A verified custom person label uses the person scale.

The motor endpoint accepts `drive:"preview"` to start motor-off Preview and
`{"dirs":[],"action":"calibrate","distance_m":1.5}` to calibrate its fresh,
fully visible box. Calibration never waits for camera I/O on the motor server.
Calibrate or STOP Preview before selecting Auto. The 0.5 m threshold is a
camera estimate, not a precise range measurement or obstacle detector; motor
coasting also affects the stopping point. Verify it on the actual chassis.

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

`simulation/` shows the person-following controller on a virtual chassis, driven by the BOX-3's real detections. Only the chassis is simulated: each `camera.detect` result travels over USB to the page, becomes a bearing and distance, goes through a heading and a distance PID loop, and ends as left and right wheel PWM duty for a differential-drive model. The page shows every stage of that signal path, the camera's boxes, a top view of the car keeping 1.0 m from the person (within the proposal's 1.5 m), and 30 s of distance and PWM telemetry, which **Download CSV** saves for the report.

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

Both USB and Wi-Fi detection requests allow 25 seconds for a response: the
firmware may wait 5 seconds for the camera and spend up to 15 seconds detecting
and retrying. Normal detections are much faster. The simulation still stops
following when its last detection becomes stale; this timeout only prevents
the bridge from abandoning a request while the firmware is still handling it.

Distance comes from the detected box's width, with **separate calibrations for
`person`, `face` and `human`** (case insensitive). The starting width estimates
are 0.15 m for a face and 0.45 m for person/human body boxes. These are rough
priors: body pose, clothing and the model's box boundaries change the estimate.
Only supported labels scoring at least 60 can become the tracked target.

To calibrate in **Live** mode, place the detected subject at a measured distance
from the camera, enter that distance in **Known distance** (0.25–5 m), and click
**Calibrate person/face/human box**. Keep the entire detection box inside the
image; the button stays disabled for stale or clipped boxes. Use a larger known
distance if a body does not fit at 1 m. The active label and whether its scale
is calibrated appear below the controls. Calibrate again when changing models
or framing conventions, even when their class names match.

Each label's calibration is saved separately for this browser and site address.
**Reset person/face/human calibration** resets only the active label. An old
`followK` calibration is imported as **face only**, never as a body calibration.
Demo uses independent default geometry, so changing a live calibration cannot
change the demo's ground-truth distances.

The BOX-3 stays on the desk, so the camera places the person in the room and the
virtual car starts at the camera and follows that position. **Flip left/right**
mirrors the boxes if the car turns the wrong way. This box-size calibration
is stored in the browser. The physical chassis uses the same box-width formula
with its own per-label calibration saved on the BOX-3.

Without the BOX-3, open `simulation/index.html` directly, or pick **Demo**: drag on the map to move the person, or tick **Person walks by itself**. Choose **Demo box → Person / Face / Human** to exercise all three profiles. The page turns the person's position into the corresponding detection boxes, at the BOX-3's measured rate and delay, and the controller sees only those.

After updating the simulation, restart the bridge and reload the page so it
serves the new `calibration.js` helper. The standalone file page loads the helper
from the same directory. Run the simulation checks independently of ESP-IDF:

```sh
node --test simulation/tests/*.test.js
python3 -B -m unittest discover -s simulation/tests -p 'test_*.py' -v
```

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
Remote defaults to the simulation bridge. Enable **Drive physical L298N robot**
in Settings to use the authenticated BOX-3 motor endpoint instead, as described
under Android manual control above. Installing the app does not flash the boards.

The [iOS companion](ios/README.md) provides the same physical Remote settings,
editable motor port, manual speed level, Auto following, motor-off Preview and
camera calibration controls. Both apps retain the simulation bridge mode.
