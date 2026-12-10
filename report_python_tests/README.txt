# Python testing file collection

This folder collects recoverable project-authored Python tests and historical
project diagnostics. Current and archived variants are kept separately. It does
not copy the upstream SDK's unrelated test suite. manifest.json records original
locations and descriptions. C/C++ harnesses are included beside their Python
wrappers where present; these harnesses are not additional Python tests.

Usage and dependencies
----------------------
Run automated tests from their ORIGINAL project environment, not this snapshot.
Relative paths locate production C/C++, Kconfig, assets, and managed cJSON files;
copying the wrappers alone does not make this a standalone test distribution.

Current firmware: prepare/build the SDK, then from .sdk/esp32/tests run:
  python3 -B -m unittest test_l298n_motor test_person_follow test_web_console -v
For another wrapper, replace those module names with its filename without .py.
Many tests compile C/C++ with host compilers and sanitizer flags; see each source.
Simulation: from the repository root run:
  python3 -B -m unittest discover -s simulation/tests -p 'test_*.py' -v
Archived tests: use their original archived project root and original toolchain;
StackForce preservation tests also need the downloaded vendor source.

Development diagnostics are REFERENCE COPIES. Their direct-execution guard is
intentional. They may contact live devices, send STOP, reserve Preview, write
local diagnostic files, or reset a board. Old ports/addresses and Windows COM
names are historical. Some require pyserial, esptool, HTTP services, or a browser
automation dependency. Credentials/bridge key have been redacted. Read the full
source and configure it deliberately before any reuse. Nothing was run against
hardware when preparing this collection. Flashing, bridge restarts, and SDK
preparation scripts are operational tools and are excluded from the test corpus.

Inventory
---------

current_firmware/test_box3_device.py
  Execute the real BOX-3 registration and guide for both feature profiles.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_box3_device.py

current_firmware/test_call_button.py
  gpio debounce and call gestures
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_call_button.py

current_firmware/test_distance_sensor.py
  Run the real VL53L0X initialization/ranging code against a register fake.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_distance_sensor.py

current_firmware/test_dma_reserve_config.py
  Internal DMA reserve check in validate_config.cmake: the build refuses ESP-IDF's reserve and the firmware's on together, and names both fixes.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_dma_reserve_config.py

current_firmware/test_grove_camera.py
  Exercise the real Grove driver with a fragmented I2C slave and faults.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_grove_camera.py

current_firmware/test_l298n_motor.py
  Exercise the real L298N module with deterministic GPIO and task fakes.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_l298n_motor.py

current_firmware/test_light.py
  External light: GPIO set-up, light.set/light.read, the console and active-low relays.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_light.py

current_firmware/test_link_dht_sensor.py
  sensor readings and disconnected sensor; feature registration and dispatch
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_link_dht_sensor.py

current_firmware/test_link_tls_resume.py
  The VM WebSocket's TLS session resumption: the tls_resume_* helpers, sliced from main/noise_control.cpp, run on the host. A connect that failed before TLS began (DNS, TCP) keeps the session; a TLS-level failure drops it.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_link_tls_resume.py

current_firmware/test_notify.py
  ntfy phone pushes: settings, request shape, photos, limits and failures.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_notify.py

current_firmware/test_person_follow.py
  Run the actual following policy and task against deterministic sensors/motors.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_person_follow.py

current_firmware/test_presence.py
  Presence watch: arrivals, leaving, screen wake, greeting calls and backoff.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_presence.py

current_firmware/test_wake_word.py
  The "Hey Muse" wake word: its wiring, feature settings and model file.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_wake_word.py

current_firmware/test_web_console.py
  Home-network web page: password, routes, photos, status, detections, the light and the console.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/overlay/esp32/tests/test_web_console.py

simulation/test_bridge.py
  Serve the browser's calibration module through the real bridge handler.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-sensors-camera/simulation/tests/test_bridge.py

archived_stackforce/test_control.py
  motion and control authority
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/stackforce/tests/test_control.py

archived_stackforce/test_link.py
  manual hardware and opt in radio
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/stackforce/tests/test_link.py

archived_stackforce/test_preservation.py
  Check preservation of vendor algorithms and rejection of control changes.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/stackforce/tests/test_preservation.py

archived_firmware/test_box3_device.py
  Execute the real BOX-3 registration and guide for both feature profiles.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_box3_device.py

archived_firmware/test_call_button.py
  gpio debounce and call gestures
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_call_button.py

archived_firmware/test_distance_sensor.py
  Run the real VL53L0X initialization/ranging code against a register fake.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_distance_sensor.py

archived_firmware/test_dma_reserve_config.py
  Internal DMA reserve check in validate_config.cmake: the build refuses ESP-IDF's reserve and the firmware's on together, and names both fixes.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_dma_reserve_config.py

archived_firmware/test_grove_camera.py
  Exercise the real Grove driver with a fragmented I2C slave and faults.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_grove_camera.py

archived_firmware/test_light.py
  External light: GPIO set-up, light.set/light.read, the console and active-low relays.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_light.py

archived_firmware/test_link_dht_sensor.py
  sensor readings and disconnected sensor; feature registration and dispatch
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_link_dht_sensor.py

archived_firmware/test_link_tls_resume.py
  The VM WebSocket's TLS session resumption: the tls_resume_* helpers, sliced from main/noise_control.cpp, run on the host. A connect that failed before TLS began (DNS, TCP) keeps the session; a TLS-level failure drops it.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_link_tls_resume.py

archived_firmware/test_notify.py
  ntfy phone pushes: settings, request shape, photos, limits and failures.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_notify.py

archived_firmware/test_presence.py
  Presence watch: arrivals, leaving, screen wake, greeting calls and backoff.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_presence.py

archived_firmware/test_robot_link.py
  Host tests for ESP-NOW packets, tracking and receiver motion policy.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_robot_link.py

archived_firmware/test_wake_word.py
  The "Hey Muse" wake word: its wiring, feature settings and model file.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_wake_word.py

archived_firmware/test_web_console.py
  Home-network web page: password, routes, photos, status, detections, the light and the console.
  Type: automated host test
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/overlay/esp32/tests/test_web_console.py

development_diagnostics/box3-bridge-live-probe.py
  Checks live bridge information and camera payload availability.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-bridge-live-probe.py

development_diagnostics/box3-bridge-probe.py
  Probes bridge HTTP endpoints and response payloads.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-bridge-probe.py

development_diagnostics/box3-camera-estimate-preview-check.py
  Checks camera-box distance and calibration readiness in motor-off Preview.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-camera-estimate-preview-check.py

development_diagnostics/box3-camera-read-check.py
  Requests detections and a JPEG and checks response/JPEG validity.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-camera-read-check.py

development_diagnostics/box3-camera-read-recheck.py
  Repeats camera/detection and photo connectivity checks.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-camera-read-recheck.py

development_diagnostics/box3-check-distance-windows.py
  Reads VL53L0X distance over the Windows serial connection.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-check-distance-windows.py

development_diagnostics/box3-check-retired-motor-port.py
  Checks behavior of a retired motor-control port.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-check-retired-motor-port.py

development_diagnostics/box3-diagnose-i2c-windows.py
  Collects serial I2C/camera diagnostic output.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-diagnose-i2c-windows.py

development_diagnostics/box3-follow-status.py
  Reads following and motor status without starting motion.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-follow-status.py

development_diagnostics/box3-isolated-motor-stability.py
  Checks isolated motor-server responsiveness alongside camera activity.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-isolated-motor-stability.py

development_diagnostics/box3-live-camera-diagnose.py
  Collects diagnostics for live camera operation.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-live-camera-diagnose.py

development_diagnostics/box3-port50000-motor-stability.py
  Checks port-50000 STOP/heartbeat latency alongside camera requests.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-port50000-motor-stability.py

development_diagnostics/box3-read-ip.py
  Reads device network/address information.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-read-ip.py

development_diagnostics/box3-remote-stability.py
  Exercises remote endpoint stability and response timing.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-remote-stability.py

development_diagnostics/box3-simulation-browser-check.py
  Checks simulation behavior through browser automation.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-simulation-browser-check.py

development_diagnostics/box3-simulation-http-check.py
  Checks simulation HTTP pages/endpoints.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-simulation-http-check.py

development_diagnostics/box3-simulation-live-check.py
  Checks simulation live-camera data flow.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-simulation-live-check.py

development_diagnostics/box3-smooth-preview-check.py
  Verifies PWM metadata and zero motor duty throughout camera Preview.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-smooth-preview-check.py

development_diagnostics/box3-torque-preview-check.py
  Verifies updated PWM/startup metadata while Preview keeps motors off.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-torque-preview-check.py

development_diagnostics/box3-verify-app-auto-follow.py
  Checks boot, idle state, authenticated STOP, and Auto request validation; does not start Auto.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-verify-app-auto-follow.py

development_diagnostics/box3-verify-isolated-motor.py
  Checks boot and STOP/validation on the earlier isolated motor endpoint.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-verify-isolated-motor.py

development_diagnostics/box3-verify-physical-remote.py
  Checks boot, idle motors, and STOP/validation for the initial physical endpoint.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-verify-physical-remote.py

development_diagnostics/box3-verify-port50000-motor.py
  Checks STOP/validation on port 50000.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-verify-port50000-motor.py

development_diagnostics/box3-verify-smooth-manual.py
  Checks manual PWM/500 ms timeout metadata and repeated STOP response latency.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-verify-smooth-manual.py

development_diagnostics/box3-verify-startup-torque.py
  Checks boot, updated PWM metadata, and STOP-only API validation.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/box3-verify-startup-torque.py

development_diagnostics/check-box3-bridge-info.py
  Checks bridge connection metadata.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/check-box3-bridge-info.py

development_diagnostics/check-box3-camera-only.py
  Requests camera detection over USB without motor commands.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/check-box3-camera-only.py

development_diagnostics/check-stackforce-compatibility.py
  Reads COM11 chip/flash/security metadata; may reset/connect to the bootloader.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/check-stackforce-compatibility.py

development_diagnostics/probe-grove-com12.py
  Probes the Grove USB serial connection on historical COM12.
  Type: hardware/network diagnostic reference (execution blocked)
  Original: /tmp/probe-grove-com12.py

Test runners
------------
test_runners/check_current_project.py
  Runs the current project host-test verification entry point; use python3 scripts/check.py from the original repository after preparing dependencies.
  Original: /home/leowe/ece655/muse-box3-sensors-camera/scripts/check.py
test_runners/check_archived_project.py
  Runs the historical project verification entry point in its archived source/SDK environment; historical results are separate from current L298N tests.
  Original: /home/leowe/ece655/muse-box3-stackforce-archive-20261207-174106/project/scripts/check.py
