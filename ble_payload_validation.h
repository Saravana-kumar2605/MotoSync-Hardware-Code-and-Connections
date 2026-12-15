#ifndef MOTOSYNC_CORE_CLUSTER_SECURITY_BLE_PAYLOAD_VALIDATION_H
#define MOTOSYNC_CORE_CLUSTER_SECURITY_BLE_PAYLOAD_VALIDATION_H

#include "validation_result.h"

namespace motosync {

// The adapter selects a kind from the existing characteristic. These values are local.
enum class BlePayloadKind {
    Navigation,
    Street,
    VibrationStrength,
    TestBuzz,
    Trip,
    Fuel,
    Battery,
    Unsupported,
};

using BlePayloadError = ValidationError;

struct BleValidationOptions {
    // The audited Android decoders accept trailing bytes. Set receiver caps only
    // when the transport or firmware contract establishes them.
    std::size_t fuel_max_bytes = std::numeric_limits<std::size_t>::max();
    std::size_t battery_max_bytes = std::numeric_limits<std::size_t>::max();
    bool reject_ascii_controls = true;
};

// Validates the existing payload only. Dispatch/update state only on None.
// Treat fuel percentage 255 as a sensor fault before using the range field.
[[nodiscard]] BlePayloadError validate_ble_payload(BlePayloadKind kind, const std::uint8_t* data,
                                                   std::size_t size, BleValidationOptions options = {},
                                                   RejectionCounters* counters = nullptr) noexcept;

} // namespace motosync

#endif
