# Limited threat analysis and risk assessment

This register covers the four active security features. The Android audit and pinned firmware source review establish the existing software behaviour and packet layouts. Actual link security, device timing, and cloud restrictions remain unverified. [Audit evidence](audit_summary.md) · [Firmware findings](firmware_integration.md)

## Method

Score impact and attack feasibility from 1 to 3 and multiply them. Impact 1 is minor reversible disruption, 2 is material loss of function or limited disclosure, and 3 is misleading rider information, unintended actuation or material credential or privacy impact. Feasibility 1 requires privileged or physical access or several prerequisites, 2 requires proximity, copy access or specific operating conditions, and 3 has a direct low-barrier exposure. Scores 1–2 are Low, 3–4 Medium and 6–9 High. These are triage priorities for credible scenarios. Reassess when the applicable assumptions change.

## Active register

| ID | Threat | Evidence and scoring rationale | Risk | Requirements |
| --- | --- | --- | --- | --- |
| R1 | Malformed BLE input | SEC-01-03, SEC-01-04, SEC-01-05. The app accepts trailing telemetry bytes and has limited enum and text checks. Material loss or misleading state requires delivery to the receiver. | 2 × 2 = 4 Medium | VAL-001, VAL-004 |
| R2 | Invalid UART input | At firmware `135a62f`, S3 `handleLine` accepts conversion counts, while `receiveSensorData` resets its index on overflow. Both DATA and APP require strict bounded validation. Falsified readings could mislead the rider, and this rating assumes physical access to the link or a controller. Prior T-11. | 3 × 1 = 3 Medium | VAL-002, VAL-004 |
| R3 | Parser and queue resource exhaustion | SEC-01-07 and SEC-01-10 show queue overflow and raw diagnostics. Traffic pressure or a stalled operation can displace important work. | 2 × 2 = 4 Medium | VAL-003, VAL-004 |
| R4 | Stale navigation and telemetry | SEC-01-06 confirms retained phone telemetry on disconnect and best-effort navigation stop. The pinned ESP32 repeats APP roughly every 500 ms, including old guidance. The source must expire accepted NAV independently. Physical cancellation remains device-dependent. | 3 × 2 = 6 High | FR-001, FR-002, FR-003 |
| R5 | Cloud credential exposure | SEC-01-01 found credential-shaped values in the tracked APK. The artifact is reachable with low barriers. Credential validity, restrictions and usage still need owner evidence. | 3 × 3 = 9 High | PRIV-001, PRIV-002 |
| R6 | Ride-history privacy exposure | SEC-01-08 found duplicate stores and narrow exclusions. History may be exposed if someone gains access to a retained copy, backup or transfer. | 2 × 2 = 4 Medium | PRIV-003 |
| R7 | Sensitive diagnostic output | SEC-01-10 confirms raw BLE payload display. Diagnostic access can disclose street text or telemetry. | 2 × 2 = 4 Medium | PRIV-004 |
| R8 | Unauthorized BLE peer access or enrollment | SEC-01-02 and SEC-01-03 show Android discovery and legacy writes. The pinned ESP32 source sets ordinary GATT properties and includes no native security configuration or owner approval path. A nearby unapproved phone could gain commands or telemetry access when legacy BLE is enabled and reachable. F4 enforcement remains blocked. | 3 × 2 = 6 High | BLE-001, BLE-002, BLE-003 |

## Residual risks

- **Peer access, integrity and replay.** F4 provides a host-tested enrollment and authorization policy. Native authenticated pairing, encrypted-link enforcement and bond revocation are unverified on hardware. Application-layer cryptographic message integrity and replay protection remain open. An enrolled or compromised phone can resend a well-formed message that passes F1 and becomes current under F2. Prior T-01–T-04 remain relevant under these conditions.
- **Compromised phone and physical access.** A compromised phone can use whatever authority the receiver provides. Access to wiring or a controller can bypass assumptions made at the BLE boundary.
- **GPS and radio.** Measurement validity and provenance depend on the actual sensors and fallback path. Radio interference can interrupt service even with correctly implemented expiry and cancellation.
- **Data copies.** Public build copies and prior backups may outlive local cleanup. Owner-side credential rotation, restriction and release review remain required. No residual risk is accepted by this document and no automotive certification is claimed.

[Requirements](security_requirements.md) · [Verification matrix](verification_matrix.md)
