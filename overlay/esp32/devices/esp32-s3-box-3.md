# Espressif ESP32-S3-BOX-3

This profile runs Muse's avatar, touch settings, push-to-talk with text replies,
optional experimental live voice calls, images, BLE setup, Wi-Fi, and the
home-network tunnel on the **BOX-3**. It is not
a profile for the original ESP32-S3-BOX or BOX-Lite.

Hardware initialization uses the pinned `espressif/esp-box-3` 3.2.0 BSP. Its
[source](https://github.com/espressif/esp-bsp/tree/master/bsp/esp-box-3) supplies
the pin map and detects the ST7789/TT21100 and ILI9341/GT911 display revisions.
The main unit has 16 MB flash, 16 MB octal PSRAM, a 320×240 touch LCD, ES8311
speaker codec and ES7210 microphone ADC.

## Build on Windows

Use an **ESP-IDF v6.0.3** PowerShell environment. The repository requires this
version; a 5.5 environment is not supported. From the repository's `esp32`
directory, define the profile arguments once:

```powershell
$box3Args = @(
    '-B', 'build-muse-espressif-box-3',
    '-DIDF_TARGET=esp32s3',
    '-DSDKCONFIG=build-muse-espressif-box-3/sdkconfig',
    '-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;devices/sdkconfig.muse;devices/sdkconfig.muse-espressif-box-3'
)
idf.py @box3Args menuconfig
```

Under **ESP32 Device SDK**, enter your SDK token from
**gadgets.muse.ai → Account → SDK tokens** (`CONFIG_GADGET_SDK_TOKEN`). Save
and exit, then build:

```powershell
idf.py @box3Args build
```

The token stays in the ignored `build-muse-espressif-box-3/sdkconfig` and the
compiled firmware. Do not put it in the board overlay or commit it. A build
without the token is useful for compilation checks, but is not a completed
pairing setup.

The firmware is `build-muse-espressif-box-3/muse-gadget.bin`. Flashing also
needs the bootloader and partition table from that directory; use `idf.py`
with the same arguments instead of writing just the app at an assumed offset.

On Linux/macOS, after activating ESP-IDF v6.0.3:

```sh
tools/muse/board.sh build box3
```

The helper uses the same build directory. Builds for different boards share
`managed_components/` and `dependencies.lock`; do not run them concurrently.

## Flash and pair

Connect a data cable to the main unit's USB-C connector. List ports without
resetting the device:

```powershell
python -m serial.tools.list_ports -v
```

The native ESP32-S3 USB Serial/JTAG device normally has VID:PID `303A:1001`.
Other Espressif boards share that ID; identify the BOX-3's port before flashing.
Replace `COM7` below with that port. To retain the factory firmware, make a
full flash backup before the first Muse flash:

```powershell
python -m esptool --chip esp32s3 -p COM7 read-flash 0 0x1000000 box3-factory.bin
idf.py @box3Args -p COM7 flash monitor
```

Store the backup outside version control. Flashing replaces the factory
firmware and its partition layout. If the port is absent or flashing cannot
connect, hold BOOT/CONFIG, tap RESET, release BOOT/CONFIG, and check ports again.
Exit the monitor with **Ctrl+]**.

Pair `MuseGadget-XXXXXX` in the Muse app, provide Wi-Fi credentials, and press
BOOT/CONFIG to confirm when prompted. Once connected, hold BOOT/CONFIG to
record a voice message and release it to send. Settings use the touchscreen.

## Controls and limits

### External DHT11 temperature and humidity

The optional `devices/sdkconfig.muse-espressif-box-3-dht11` overlay enables
`sensors.read` for an external DHT11. Load it after this board's normal
overlays. It uses the pinned BSD-3-Clause `esp-idf-lib/dht` 1.2.0 driver.

Disconnect USB power before wiring. Follow the sensor module's printed pin
labels; three-pin modules do not all use the same left-to-right order.

| DHT11 label | BOX-3 connection |
|---|---|
| VCC / + | 3V3 |
| DATA / OUT / S | GPIO13, PMOD2 IO1 |
| GND / - | GND |

Use a 4.7–10 kΩ pull-up from DATA to 3V3 if the module has no pull-up. A bare
four-pin DHT11 also has an NC pin: leave it disconnected. Keep DATA at 3.3 V
logic; do not connect a 5 V pull-up to the ESP32. GPIO13 is shared with the
dock's SD interface, so do not use SD on that pin at the same time.

The background task samples every 5 seconds. `sensors.read` returns
`temperature` in `celsius` and `humidity` in `percent_rh`, each with `value`
and `age_s`. After 30 seconds without a valid reading it returns a
`no_readings` error. Missing sensors never produce made-up measurements.

After wiring, power on, wait at least 5 seconds, and ask Muse to read the
BOX-3's current temperature and humidity. If voice is unavailable, ask in
the Muse phone app's text chat. The serial log reports `DHT11 readings` once
when a reading succeeds, and again after a sensor recovers.

Pin reference: [Espressif BOX-3 BSP](https://github.com/espressif/esp-bsp/blob/master/bsp/esp-box-3/include/bsp/esp-box-3.h).

### External Grove Vision AI V2 camera

The optional `devices/sdkconfig.muse-espressif-box-3-grove-camera` overlay
adds `camera.capture` for an OV5647 connected to Grove Vision AI V2. No
inference model is required: the Grove firmware's `AT+SAMPLE=1` returns a
JPEG for Muse to inspect. The Grove keeps its existing firmware.

The same overlay adds `camera.detect`, which runs the model flashed on the
Grove (with SenseCraft AI) once on the Grove itself, using `AT+INVOKE=1,0,1`,
and returns only its results, without a photo:

```json
{"model": "Person Detection", "count": 1, "units": "fraction", "inference_ms": 42,
 "objects": [{"label": "person", "score": 87, "x": 0.25, "y": 0.5, "w": 0.21, "h": 0.42}]}
```

`x`, `y` are the box centre and `w`, `h` its size. When the Grove's event
includes the frame `resolution`, they are fractions of it (`units:
"fraction"`); the documented SSCMA event can omit it, and then the Grove's
pixel values are returned unchanged with `units: "pixels"`. Grove firmware
2025.01.02 with a Face Detection model sends `resolution` (640x480), so its
results are fractions; that firmware's own `count` can disagree with its box
list, so `count` here is always computed from the results. Point models add
`points`, and
classification models add `classifications` with `label` and `score`.
At most 20 entries are listed per kind; `count` keeps the total. Labels
and the model name come from the description SenseCraft stores with
`AT+INFO`; without it, labels fall back to `class N`. When no usable model is
flashed, the Grove rejects `AT+INVOKE` and the command returns an error
asking for one. Detection shares the capture's busy flag, has a 15-second
deadline and does not transfer an image. Each reply, and the result event,
must arrive within 4 seconds. On the BOX-3 about one run in ten lost a reply
or hit an I2C error, while the same commands over the Grove's USB port never
failed, so after a lost reply or an I2C error the whole sequence runs once
more within the deadline. A rejection from the Grove is not retried, and an
I2C error is never reported as a missing model.

BOX-3 builds describe themselves with the upstream gadget contract:
`device_family: gadget`, `model_id: muse-gadget-espressif-box-3`, and a
`device.guide` command. The guide describes only features enabled in that
build. `>device_test` on USB prints this identity, the compiled commands,
and the same cached DHT result returned by `sensors.read`.

Disconnect both USB cables before wiring. Use the **XIAO expansion header's
3.3V-side signals**, not the four-pin Grove connector's 5V-side signals:

| Grove Vision AI V2 XIAO header | BOX-3 |
|---|---|
| D4 / SDA | GPIO39, PMOD1 IO3 |
| D5 / SCL | GPIO21, PMOD1 IO5 |
| GND | GND |

Power both boards from their own USB ports; do not interconnect the power
pins. The camera's CSI ribbon connects to the Grove. GPIO13 stays available
for the DHT11 and GPIO41 stays assigned to the external call button.

Espressif's BSP allocates both hardware I2C controllers at startup, including
the dock's unused GPIO41/40 controller. The camera instead uses Espressif's
`i2c_bus` 1.5.2 software I2C implementation on GPIO39/21 configured for 200 kHz.
The physical clock rate also depends on software and GPIO overhead. On the
tested setup, 400 kHz timed out; 200 kHz completed five consecutive captures.
The Grove slave address is 0x62. Captures run in a separate task, have a 22-second
deadline, reject overlapping requests and invalid images, and return
`{format:"jpeg-base64",data_base64:"..."}` using the existing Muse command
contract. A failed or unplugged camera returns an error; it does not return
a cached photo. No continuous stream is started.

An invalid image response is retried once with a new sample if at least four
seconds remain in the same 22-second deadline. Persistent invalid images,
memory errors and unavailable hardware return an error without a photo.
The registration and device guide request a new capture for every current-scene
question and require waiting for its result, including across voice calls.
Starting a call does not itself take a photo or clear Muse's remote history;
these instructions do not enforce the server's image-selection behavior.

The camera overlay reduces static Wi-Fi TX buffers from eight to four.
Each buffer costs about 1.6KB of internal RAM; with the UI and voice TLS
session, eight could leave only 13KB DMA RAM while registration was pending,
below Noise's unchanged 16KB send reserve. That stalls `link.register` before
it is sent, despite a healthy control WebSocket. Check for both
`sent link.register` and `link.register acked`; a generated command list or
a connected WebSocket alone does not prove the server received the tools.

If Muse denies access to both camera and environmental sensors, compare
`>device_test` with those registration logs before rewiring hardware. After
a firmware update, end an existing voice call and start a fresh one. A phone
text-chat request to read `device.guide` and then `sensors.read` distinguishes
tool discovery from the live-voice service's tool access. An agent's verbal
denial alone does not establish that either hardware driver has failed.

To test locally, send `>camera_test\n` over the BOX-3 USB console. The
asynchronous `@camera` JSON response contains either a JPEG in base64 or
an error. Close other serial clients before testing; avoid opening the
Grove serial port during a BOX-3 capture because its USB control lines can
reset the Grove. In Muse, ask it to take a photo with this device's
`camera.capture` command and describe it.

`>camera_detect\n` runs one detection and prints `@camera_detect` with the
same payload as `camera.detect`, or an error. In Muse, ask whether anyone is
in front of the device and whether it used `camera.detect`.

#### Presence watch

The optional `devices/sdkconfig.muse-espressif-box-3-presence` overlay
(`CONFIG_HOMEHUB_BOX3_PRESENCE`) runs one detection every 2 seconds in a
low-priority task, without the model description or a retry, and pauses
during calls. Two of the last three checks with an object scoring at least
`CONFIG_HOMEHUB_BOX3_PRESENCE_MIN_SCORE` (60) mean someone arrived; 30 seconds without one, counted from the end of a call if
one was on, mean they left. A failed check changes nothing; after three in a
row the checks back off to 4, 8, 16, 32 and then 60 seconds, and return to
2 seconds once the Grove answers. A check never waits for the camera: while
a capture or detection holds it, that check is skipped. `camera.capture` and
`camera.detect` wait up to 5 seconds for a check to finish (the detect
timeout is 25 seconds for this).

An arrival wakes the screen, or keeps it awake. With
`CONFIG_HOMEHUB_BOX3_PRESENCE_GREET`, it then taps the call button's
gesture to start a call, which opens with Muse's greeting
(`CONFIG_MUSE_REALTIME_VOICE_GREETING`, on in the voice overlay). There is
no call for the first arrival after start-up, within
`CONFIG_HOMEHUB_BOX3_PRESENCE_GREET_COOLDOWN_S` (1800) of the last one, or
while a call is on, the menu is open, Muse is not idle, or a call cannot
start (`muse_voice_call_ready()`: offline, the tap would record a voice
note instead); `link.presence`
logs the reason.

`presence.read` returns `camera` (`starting`, `ok`, `not answering` or
`paused during a call`), `present` (null before the first check) and
`arrived_s`, `last_seen_s` and `last_left_s` in seconds ago, null when
unknown. `>presence` prints the same payload as `@presence`.

With `CONFIG_HOMEHUB_BOX3_PRESENCE_NOTIFY`, each arrival except the one at
start-up also starts a push task (8 KB PSRAM stack) that POSTs a text
message to `<server>/<topic>` on an ntfy server, or PUTs a fresh JPEG with
the text in the `Message` header when `>notify_photo=1`. At most one push
runs at a time and one is started per minute. Before connecting it checks
that DMA-capable and internal memory both keep the Noise link's 16 KB
transmit reserve plus 4 KB, as image downloads do (TLS buffers are in
PSRAM); otherwise the push is skipped. The topic,
server and photo setting are NVS keys (`notify_topic`, `notify_server`,
`notify_photo`) set from the USB console; with no topic nothing is sent.
`>notify` prints `@notify` with the settings, the topic shortened to its
first three characters, and the last result.

With `CONFIG_HOMEHUB_BOX3_WEB`, `esp_http_server` serves three routes on
port 80, all behind HTTP Basic authentication (user `box3`, the NVS key
`web_password`): `/` is the page, `/status` returns
`{"presence": presence_status(), "sensors": ...}`, and `/photo.jpg` takes a
photo with `grove_camera_capture()` and returns the JPEG, or 503 with the
camera's error; one photo runs at a time. The server task's 8 KB stack is
in PSRAM, and it keeps at most 3 client sockets (LRU purge on) within
`CONFIG_LWIP_MAX_SOCKETS=10`. Nothing listens until a password is set.

References: [Grove circuit diagram](https://files.seeedstudio.com/wiki/grove-vision-ai-v2/Grove_Vision_AI_Module_V2_Circuit_Diagram.pdf),
[Seeed SSCMA I2C implementation](https://github.com/Seeed-Studio/Seeed_Arduino_SSCMA/blob/main/src/Seeed_Arduino_SSCMA.cpp),
[SSCMA-Micro AT protocol](https://github.com/Seeed-Studio/SSCMA-Micro/blob/main/docs/protocol/at-protocol-en_US.md).

### Built-in controls

Ordinary voice notes return text captions. The speaker and MP3 decoder are
available, but `start_tts()` has no text-to-speech provider configured.

The optional `devices/sdkconfig.muse-espressif-box-3-voice` overlay enables
the SDK's experimental live voice calls and a greeting when a call starts.
Tap BOOT/CONFIG once to start a call, then press it again to hang up. Holding
the button still sends an ordinary voice note. The Muse account/VM must
accept gadget voice calls; a successful firmware build alone does not
verify server support. DHT11 sensor commands stay available during calls.

### External GPIO41 call button

The optional `devices/sdkconfig.muse-espressif-box-3-call-button` overlay
adds a normally-open momentary button between **GPIO41 (PMOD1 IO8)** and
**GND**, using the internal pull-up. The button needs no power connection.
GPIO41 must not also be used for the optional dock I2C SDA bus.

Disconnect USB before wiring. For a four-leg tactile switch, use a pair of
contacts that connect only when pressed. After reconnecting, return to the
Muse home screen. A press starts a call; the next press hangs up. The
40 ms debounce produces one short SDK gesture even if the physical button
is held, so this button does not turn a long hold into a voice note.

A button held during boot is ignored until released. Settings menus ignore
this button to avoid selecting a menu item; a sleeping screen's first press
wakes it. Do not hold BOOT while using GPIO41. The timer callback only posts
input edges; existing Muse input and voice tasks handle setup and hang-up.

### External light on GPIO38

The optional `devices/sdkconfig.muse-espressif-box-3-light` overlay adds
`light.set` (`on`: true or false) and `light.read` on **GPIO38 (PMOD1 IO7)**,
a pin the profile leaves free. The GPIO only signals at 3.3 V and a few mA:

| Load | Wiring |
|---|---|
| LED | GPIO38 → 220–330 Ω resistor → LED anode; LED cathode → GND |
| Relay module (3.3 V logic) | IN/S → GPIO38, VCC → 3V3, GND → GND; the relay switches the lamp |

Disconnect USB before wiring. Never connect a lamp, mains or a 5 V pull-up to
the GPIO. For a mains lamp use only a ready-made, enclosed relay or switched
outlet rated for it. The pin is driven to the off level before it becomes an
output, so the light does not flash at start-up, and it stays off after every
restart. For a relay module that switches on when its input is low, set
`CONFIG_HOMEHUB_BOX3_LIGHT_ACTIVE_LOW=y`. `>light`, `>light=on` and
`>light=off` test it on the USB console; the web page has a button and its
`/status` reports `light.on`. Switching from the page needs the `X-BOX3`
request header, which a cross-site form cannot send.

### "Hey Muse" wake word

The optional `devices/sdkconfig.muse-espressif-box-3-wakeword` overlay starts
a call when it hears "Hey Muse", the same as a call button press. It needs no
wiring: it listens to the same idle microphone audio the voice task already
reads for its 320 ms pre-roll, so it stops listening during calls and voice
notes and while the hardware mute switch is on. Settings menus ignore it.

The model is a microWakeWord streaming model (`main/wake_word_model.tflite`,
62 KB, trained as described in `training/`), run with TensorFlow Lite Micro.
The model, its 32 KB tensor arena and the audio frontend are in PSRAM;
measured on the BOX-3 it takes about 280 bytes of internal RAM, and the
internal heap's low-water mark stays at 18 KB as without it. A detection
needs the mean probability of the last five inferences above
`CONFIG_HOMEHUB_BOX3_WAKE_WORD_CUTOFF` (default 250, i.e. 0.98).

- BOOT/CONFIG (GPIO0): pairing confirmation, push-to-talk and wake from sleep.
- The hardware microphone mute button cuts ADC power and its data output.
  The port reads its active-low status on GPIO1 and reinitializes the ES7210
  after unmuting; it also boots while muted. A short settling interval after
  unmute is discarded. The button is not reassigned as a menu button.
- The capacitive home button is not integrated; use touch settings.
- Power off puts the ESP32 into deep sleep and disables the backlight and
  speaker amplifier. It cannot disconnect USB power; dock peripherals may
  stay powered. BOOT/CONFIG or RESET wakes it.
- Dock sensors, SD card, IR and battery telemetry are not integrated. Voice
  uses the SDK's existing push-to-talk processing; the optional wake word
  only starts a call.

## Hardware verification

Booting, display, touch, BLE pairing and audio capture have been checked on a
BOX-3. Complete these checks before treating the port as fully hardware-tested:

1. Boot reports the BOX-3 board name and PSRAM, without panics or reset loops.
2. The display has correct colors/orientation and touch aligns at all corners.
3. BLE pairing, button confirmation and Wi-Fi reconnect work.
4. Push-to-talk records intelligible audio, spoken replies play, volume and
   microphone gain work, and the hardware mute button silences capture.
   Unmuting must restore speech without RESET; also test booting while muted.
5. Images and settings work while the network session remains connected.
6. Screen timeout, touch/button wake, power off and BOOT/CONFIG wake work.
