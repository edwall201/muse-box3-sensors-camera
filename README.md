# Muse BOX-3: Camera, Temperature/Humidity and Call Button

Muse realtime voice on the ESP32-S3-BOX-3, with a DHT11 sensor, a Grove Vision AI V2 / OV5647 camera and an external call button.

| Feature | Interface |
|---|---|
| Temperature, relative humidity | `sensors.read`; refreshed every 5 seconds, each reading includes its age |
| Photo capture | `camera.capture`; returns a 640 × 480 JPEG fetched from the Grove over I²C |
| Device guide | `device.guide`; hardware usage notes generated from the enabled features |
| Realtime voice | The Muse SDK's built-in calls |
| External button | GPIO41; press to start a call, press again to hang up |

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

The OV5647 connects to the Grove Vision AI V2 with a CSI ribbon cable. The BOX-3 and the Grove are each powered over their own USB; do not connect their power pins together. Use the **3.3 V side** of the XIAO expansion header for the camera signals. Do not wire the 5 V-side signals of the Grove 4-pin connector directly to ESP32 GPIOs.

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

After flashing, pair the BOX-3 in Muse and set up Wi-Fi. The camera and sensors are reached through device commands: in a text chat, you can first ask Muse to read `device.guide`, then call `sensors.read` or `camera.capture`.

## Verification

```sh
python3 scripts/check.py
```

This runs 51 host tests covering the button, sensor, camera, device registration, DMA memory, TLS reconnects and the chat connection. Build once first so ESP-IDF fetches the dependencies under test, such as cJSON.

Verified on hardware: live DHT11 readings, the BOX-3 fetching a 640 × 480 JPEG over I²C, the server accepting the command registration, and use from Muse text chat and voice. Realtime voice on the service side still depends on the account and the Muse version.

The memory and connection update was also retested on the BOX-3: boot, command registration, fresh sensor readings, JPEG capture, and two voice-session reconnects. Calls with the actual microphone and speaker still need to be confirmed separately. Firmware builds pass for both the BOX-3 and the Waveshare S3 1.75C; the latter is compile-tested only.

USB diagnostic commands:

```text
>device_test
>camera_test
```

`device_test` reports the device identity and the current sensor cache; `camera_test` asynchronously returns one JPEG as Base64.

The Wi-Fi static TX buffer count is set to 4 to keep enough DMA memory for sending the command list. When checking logs, look for both `sent link.register` and `link.register acked`. A successful WebSocket connection alone does not confirm that the commands were delivered.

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
- `upstream.json`: the Muse SDK source, version and ESP-IDF version.

This project is licensed under Apache-2.0 and is based on a pinned version of the [Muse Gadget SDK](https://github.com/facebookincubator/muse-gadget-sdk). See [LICENSE](LICENSE) and [NOTICE](NOTICE) for the original license and dependency information.
