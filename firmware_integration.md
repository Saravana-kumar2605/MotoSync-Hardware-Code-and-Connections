# Firmware integration guide

The source patches target firmware commit `135a62f8cde72412288e4b7e75b24f3b69287c01`. The package contains F1/F2 integration code, the host-tested F4 policy, fixtures and an acceptance checklist. Both board builds and all device checks remain pending. [Pinned firmware tree](https://github.com/Saravana-kumar2605/MotoSync-Hardware-Code-and-Connections/tree/135a62f8cde72412288e4b7e75b24f3b69287c01)

| Sketch | Change |
| --- | --- |
| ESP32 bridge | Validate direct GATT events using the native event length, handle and connection instance. Empty Street writes clear the name. The ESP32 owns navigation freshness and emits existing direction 255 when guidance expires or stops. Same-connection street data can recover on the next valid navigation message. Trip data requires a new accepted trip. The GPIO owner consumes a cancellation before any replacement test buzz. Existing strength and disabled pin settings are preserved. |
| ESP32 sender | Check both `snprintf` results before sending. Keep the original UART fields and remove full DATA and APP payload echoes from USB diagnostics. |
| ESP32-S3 receiver | Bound framing and work per loop. Validate DATA and APP into separate snapshots before publication. Keep commas and empty street text, and hide street and trip when direction is off. Use fresh DATA for real fuel/range and speed eligibility. Preserve the existing simulated speed, RPM and battery paths. |
| F4 gate | Legacy BLE is off by default. `MOTOSYNC_ENABLE_LEGACY_BLE_TEST=1` explicitly enables the pinned legacy BLE path for isolated, authorized bench checks. That configuration does not provide enrolled-device access control. Deployment requires the native F4 gate described separately. [F4 integration contract](ble_device_access.md) |

Provisional settings are DATA 2 s, APP heartbeat 3 s, ESP32 BLE navigation 3 s, and Android fuel and battery 3 s each. ESP32 firmware uses `esp_timer_get_time()` divided to monotonic milliseconds for freshness and remote pulse timing. The S3 checks APP bridge liveness separately from DATA and uses the existing off direction sent by the ESP32. It has no direct knowledge of the original navigation sample age. The 500 ms APP heartbeat and 200 ms display update budget affect visible transition latency. Receipt freshness does not prove packet origin, GPS measurement freshness or replay resistance.

## Apply and prepare the two sketch layouts

Set `$firmware` to a clean, authorized checkout at the pinned hash, and work from the package root. The S3 source has CRLF line endings in the pinned Git blob. Preserve them during patch application.

~~~powershell
$esp = (Resolve-Path docs/security/patches/firmware-esp32-135a62f.patch).Path
$s3 = (Resolve-Path docs/security/patches/firmware-esp32-s3-135a62f.patch).Path
if ((git -C $firmware rev-parse HEAD) -ne '135a62f8cde72412288e4b7e75b24f3b69287c01') {
    throw 'Unexpected firmware patch base'
}
git -C $firmware -c core.whitespace=cr-at-eol apply --whitespace=error --check $esp $s3
if ($LASTEXITCODE -ne 0) { throw 'Patch preflight failed' }
git -C $firmware -c core.whitespace=cr-at-eol apply --whitespace=error $esp $s3
if ($LASTEXITCODE -ne 0) { throw 'Patch application failed' }
python -B tools/prepare_firmware_sketches.py $firmware build/sketches
if ($LASTEXITCODE -ne 0) { throw 'Sketch preparation failed' }
~~~

`build/sketches/ESP32_Code/ESP32_Code.ino` and `build/sketches/ESP32_S3_Code/ESP32_S3_Code.ino` are separate primary sketches. Each includes the portable sources under its own recursively compiled `src/core/` tree. The layout generator verifies the patch base and resulting source blobs. F4 sources are provided separately in `core/` and are not wired into a deployed sketch. [Arduino sketch layout](https://docs.arduino.cc/arduino-cli/sketch-specification/)

| Target | Required configuration and dependencies |
| --- | --- |
| ESP32 bridge | An Arduino-ESP32 board profile matching the ESP32-WROOM-32-class hardware, 12-bit ADC and the existing UART/GPIO assignments. Require C++17 and the native Bluedroid Arduino `BLEDevice` library for this candidate. Existing dependencies are Wire, Adafruit MPU6050, Adafruit Unified Sensor, Adafruit BusIO where required by the MPU6050 version, BH1750 and TinyGPSPlus. |
| ESP32-S3 display | An Arduino-ESP32 profile matching the exact ESP32-S3 display board and its flash, PSRAM, partition, and USB options. Require C++17 and the existing Arduino_GFX display library. Existing RGB display and backlight configuration come from the original sketch. |

The repo has no pinned FQBNs, board options or core/library versions. Reviewed Arduino-ESP32 source tags 2.0.17 and 3.3.5 both expose the native Bluedroid GATT event hook. Core 2.0.17 defaults to C++11. Use a maintainer-approved C++17 configuration, inspect the final compiler flags and compile each profile before flashing. Floating `std::from_chars` is unnecessary. The parser checks the whole decimal token before bounded `strtod` conversion in the C numeric locale and rejects non-finite or unrepresentable results. [2.0.17 compiler recipes](https://github.com/espressif/arduino-esp32/blob/2.0.17/platform.txt) · [3.3.5 Bluedroid implementation](https://github.com/espressif/arduino-esp32/blob/3.3.5/libraries/BLE/src/BLEDevice.cpp)

## Host and target acceptance

Run from a C++17 developer shell with CMake, Ninja and CTest:

~~~powershell
foreach ($config in @('Debug', 'Release')) {
    $out = "build/security-compat-$config"
    cmake -S tests -B $out -G Ninja "-DCMAKE_BUILD_TYPE=$config"
    if ($LASTEXITCODE -ne 0) { throw 'Configuration failed' }
    cmake --build $out
    if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
    ctest --test-dir $out --verbose
    if ($LASTEXITCODE -ne 0) { throw 'Tests failed' }
}
~~~

- [ ] Build both exact board profiles. Confirm C++17, C locale and numeric conversion boundaries, expected GATT callbacks, UART framing and memory/loop timing. Use redacted logs even during bench checks. Vendor library debug logging can expose message bytes at verbose levels.
- [ ] Check all legal BLE navigation codes, empty and comma-containing street text, same-road recovery, BLE reconnect and arrival timeout. Confirm production Android handles pairing and configuration at both callback API levels.
- [ ] Pass DATA and APP interleaved at the existing cadence. Exercise malformed input, overflow recovery, independent S3 data expiry, APP loss and continued APP heartbeats after BLE navigation expiry. Confirm the existing display fallback and fuel measurement isolation.
- [ ] Measure disconnect/expiry-to-output-off under sensor and UART load with the existing haptic owner. Confirm cancellation never enables an unavailable pin and that strength survives cancellation. Verify retired events against the selected backend's connection ordering.
- [ ] Before enabling deployment, verify owner commissioning, authenticating two enrolled phones, third-phone refusal, security loss, privacy-address reconnect, rediscovery after restart, bond removal and persistent policy failure scenarios. [Verification matrix](verification_matrix.md)
