# Security verification matrix

Run the standalone host suite in Debug and Release from a C++17 developer shell. Use synthetic input, an injected monotonic clock and a fake actuator for independent development. Reserve BLE, UART, backup and motor stop evidence for authorized integration. Report redacted results tied to source revisions and configuration. [Run instructions](../../README.md#repository-and-host-tests)

| Test | Threat → requirement | Host or release check | Remaining integration evidence |
| --- | --- | --- | --- |
| VR-01 | R1 → VAL-001 | C++ and Kotlin tests pass shared approved-format fixtures and compare decisions on deterministic inputs. Tests cover both telemetry length policies, unknown kinds, malformed UTF-8 and fuel fault. Fake receivers preserve accepted navigation on rejection. | Verify UUID mapping, firmware lengths and live state gating. |
| VR-02 | R2 → VAL-002 | C++ tests pass interleaved DATA/APP, LF and CRLF, comma-containing and empty street tails, all field domains, safe numeric narrowing, exact byte limits and recovery without partial updates. | Compile and verify live framing and accepted fields on both controllers. |
| VR-03 | R3 → VAL-003 | Tests exercise exact and exceeded UART buffer limits and demonstrate recovery. BLE work is limited to the known payload fields and at most 20 street bytes. | Verify live queue budgets, receive-loop limits, target memory and timing. |
| VR-04 | R1, R2, R3 → VAL-004 | Host tests verify redacted reason counts, one increment per rejection and saturation at 65,535. Validators produce no raw diagnostic output. | Verify live diagnostic summaries and adapter rejection counts. |
| VR-05 | R4 → FR-001 | C++ and Kotlin fake-clock tests cover unavailable defaults, time zero, independent deadlines, boundary expiry, time regression and signed timer limits. Firmware host tests also cover DATA/APP isolation and continued APP heartbeats after navigation expires. | Confirm approved deadlines, poll cadence and real clock behaviour. |
| VR-06 | R4 → FR-002 | F1-gated tests compare state and timestamps after rejected, unrelated and retired events. Reconnect starts fresh and new accepted data restores validity. C++ verifies UART isolation from BLE. | Exercise reconnect and late callbacks with the team adapter. |
| VR-07 | R4 → FR-003 | Both languages verify one cancellation of applicable remote work on navigation expiry, explicit stop, disconnect or observed clock fault. A fake sink drops queued work, and delayed retired callbacks fail to enqueue. | Verify real actuator queue invalidation and measure actual motor stopping on authorized hardware. |
| VR-08 | R5 → PRIV-001 | Python tests cover seeded tracked text, synthetic APK/AAB files, binary text, redacted output, tracked package detection and exit statuses. | Scan staged source and the intended release packages. |
| VR-09 | R5 → PRIV-002 | Synthetic tests distinguish public Firebase fields, owner-approved Google client keys and confidential credentials. Release gate documented. | Owner records review, versioned remediation and relevant cloud restrictions before release. |
| VR-10 | R6 → PRIV-003 | JVM tests cover duplicate cleanup and retry, delete and reset across restart, and storage failures. Static tests check the manifest and exclusions for backup and transfer. | Verify Android upgrade, deletion, restart, backup and transfer on authorized devices. |
| VR-11 | R7 → PRIV-004 | JVM tests verify redacted metadata, accepted/rejected messages, ring eviction and saturation. Patch checks verify both link call sites. | Inspect Android debug and release diagnostic paths. |
| VR-12 | R8 → BLE-001 | Simulate current security evidence and deny unauthenticated, unencrypted, unbonded, unresolved and unknown peers. Verify F4 precedes F1/F2 and that retiring a revoked connection cancels remote work. | Verify native permissions and current connection evidence on all protected GATT paths. |
| VR-13 | R8 → BLE-002 | Exercise empty startup, owner approval, two enrollments, duplicate no-op, third-phone refusal, and removal, replacement and reset. | Verify owner controls, authenticated pairing, bond identity and native removal, including Android compatibility. |
| VR-14 | R8 → BLE-003 | Simulate reboot, corrupt snapshots, load and write failures, owner recovery and 16-bit counter saturation. | Verify atomic persistence, recovery after power loss, boot reconciliation and redacted runtime diagnostics. |

## F1 host evidence

Fresh x64 MSVC/Ninja builds completed in Debug and Release. Both passed `signal_test`, `ble_payload_validation_test` and `uart_record_validation_test` (3/3 each). Kotlin 2.2.10 with Temurin JDK 17 passed the standalone tests.

- Both C++ configurations and Kotlin agreed on all 74 shared fixtures and 2,048 generated BLE payloads. Each rejected 1,845 of the generated payloads. Additional checks exercised state gating and counter saturation.
- Each C++ UART run passed 59 named checks, plus 512 deterministic malformed records and 512 following recovery records. Additional repeated input drove rejection counters to saturation.

BLE fixtures are synthetic examples of the audited Android formats. UART fixtures use the supplied layout and synthetic integration settings. ESP32 and Android packet-validation adapter checks remain pending. [Packet validation and integration](packet_validation.md)

## F2 host evidence

- Fresh x64 MSVC/Ninja builds passed four CTest targets in Debug and Release. Kotlin 2.2.10 with Temurin JDK 17 passed the BLE validation and freshness suites.
- Both C++ builds and Kotlin matched all **62** shared BLE freshness events, including signal status, timestamp, decoded value, cancellation output and simulated queue state. Each C++ build also passed **12** UART freshness and isolation checks. Additional checks covered invalid deadline configuration and expiry at the signed clock limit.
- The shared fixture uses synthetic 5, 6 and 7 ms deadlines for navigation, fuel and battery. These values exercise boundaries on the host. Device deadlines, timing adapters, and physical stop limits remain open. [Firmware integration hooks](firmware_integration.md#minimum-changes-at-the-existing-boundaries)

## F3 host evidence

- Python passed ten release-scan tests. Kotlin passed nine privacy scenarios, including actual JVM temporary-file deletion and restart simulations.
- Thirteen static checks passed for the Android patch pinned to `a5fc4f8061d8436d5c4453c756da773c848e2ba8`. They cover applicability, changed paths, backup and transfer structure, local persistence and diagnostic call sites, and tracked APK metadata. The APK blob was not needed.
- F1 and F2 passed all four CTest targets in fresh x64 MSVC/Ninja Debug and Release builds. Kotlin passed the existing suites and both C++ builds matched the Kotlin decisions for 2,122 BLE validation cases and 62 freshness events.

The Android app, Android backup/transfer, live BLE and cloud restrictions remain unverified. [F3 integration and release gates](android_privacy.md)

## F4 host evidence

- Fresh x64 MSVC/Ninja builds passed all five CTest targets in Debug and Release. The new `ble_device_access_test` passed **65 checks per build** with simulated storage, stack evidence and F1/F2 dispatch.
- All three existing Kotlin JVM suites passed. C++ and Kotlin matched on 2,122 legacy BLE inputs and 62 freshness events. Ten Python scanner tests and 13 static Android patch checks passed.
- No live BLE or native bond storage was exercised. Confirm the deployed firmware backend, owner path, link security, revocation and phone compatibility before enabling F4. [Integration contract](ble_device_access.md)

## Final combined and packaging evidence

- `security_pipeline_test` exercises `VAL-001`, `FR-001`–`FR-003`, and `BLE-001`–`BLE-003` through F4 → F1 → F2 → simulated dispatch. All 16 checks passed in both builds. Unauthorized and malformed inputs left accepted state and deadlines unchanged. Applicable expiry, disconnect and revocation each cancelled queued remote work once.
- Kotlin encoder and patched-protocol checks extend `VR-01`. Consolidated patch verification extends `VR-01`, `VR-05`, `VR-06`, `VR-10` and `VR-11`. F3 retained independent JVM and Python evidence for `VR-08`–`VR-11`.
- The final report records all suites, the desktop performance results and the transfer plan. [Final verification](security_verification.md)

## Pinned integration corrections

- MSVC 19.52 and Ninja passed 8/8 CTest targets in both Debug and Release, including 40 firmware bridge checks, the F4 policy's existing 65 checks, and all 59 baseline UART checks plus 512 malformed records and 512 recoveries. The new bridge tests cover retired callbacks, same-road recovery, explicit stop, haptic cancellation and repeated navigation-off heartbeats.
- Kotlin 2.2.10 and Temurin JDK 17 matched both C++ builds for 74 shared and 19 pinned positive BLE examples, 2,048 deterministic BLE inputs and 62 freshness events. Kotlin passed 12 street encoder checks, nine privacy scenarios and 18 patched-protocol/reconnect-cache checks. Python passed all ten scanner tests.
- Both firmware patches applied to `135a62f` and produced the expected source blobs in two separate sketch layouts. The consolidated Android patch applied to `a5fc4f8` and passed 22 static checks, including notification callback paths, single disposal, group-ride preservation and validated outbound caching.
- The host C++17 standard-library probe covered floating-point `from_chars` and the deployed candidate's `strtod` alternative. Arduino CLI 0.35.3 had AVR 1.8.6 only. ESP32/ESP32-S3 target compilation and Android framework compilation were unavailable. No physical timing, pairing, haptics, backup/transfer or deployment claims follow from these checks. [Firmware acceptance](firmware_integration.md#host-and-target-acceptance) · [Android acceptance](android_integration.md#device-and-release-acceptance-checklist)
