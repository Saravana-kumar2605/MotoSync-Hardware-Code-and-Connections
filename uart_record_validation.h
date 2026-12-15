#ifndef MOTOSYNC_CORE_CLUSTER_SECURITY_UART_RECORD_VALIDATION_H
#define MOTOSYNC_CORE_CLUSTER_SECURITY_UART_RECORD_VALIDATION_H

#include "validation_result.h"

#include <optional>

namespace motosync {

struct UartVehicleRecord {
    double ax, ay, az;
    double gx, gy, gz;
    double temperature, lux, latitude, longitude, speed;
    bool gps_fix, sound;
    std::uint32_t fuel_raw;
    double fuel_percent;
    bool mpu_ok, light_ok;
};

struct UartAppRecord {
    bool ble_connected;
    std::uint8_t direction;
    std::uint16_t distance, eta;
    std::uint32_t remaining;
    std::uint8_t buzz;
    std::uint16_t range;
    std::array<char, 21> street;
};

struct NumericRange {
    double minimum;
    double maximum;
};

struct UartValidationConfig {
    static constexpr std::size_t buffer_capacity = 512;

    // The adapter must supply the framing delimiter and ADC maximum.
    explicit UartValidationConfig(char delimiter, std::uint32_t fuel_adc_max) noexcept
        : delimiter(delimiter), fuel_adc_max(fuel_adc_max) {}

    char delimiter;
    std::uint32_t fuel_adc_max;
    // Includes a CR if present, excludes the delimiter.
    std::size_t max_record_bytes = buffer_capacity;
    bool allow_cr_before_lf = false;
    bool require_integer_percent = false;
    bool require_float_measurements = false;
    // Zero disables APP. Nonzero caps the APP body, excluding CR and LF.
    std::size_t max_app_body_bytes = 0;
    // Pinned ESP32 sender: 219 DATA bytes, 119 APP bytes, optional terminal CR.
    [[nodiscard]] static UartValidationConfig esp32_bridge() noexcept;
    std::optional<NumericRange> acceleration, gyroscope, temperature, lux, speed;
};

struct UartValidationResult {
    // None with no record means that no complete record or rejection occurred.
    ValidationError error = ValidationError::None;
    std::optional<UartVehicleRecord> record;
    std::optional<UartAppRecord> app;
};

class UartRecordValidator {
public:
    explicit UartRecordValidator(UartValidationConfig config) noexcept;

    [[nodiscard]] bool configured() const noexcept { return configured_; }
    [[nodiscard]] UartValidationResult push(char byte) noexcept;
    // Call only at a genuine stream boundary. Pending bytes are rejected, and
    // an overflow already reported by push is not counted again.
    [[nodiscard]] UartValidationResult finish() noexcept;
    [[nodiscard]] const RejectionCounters& counters() const noexcept { return counters_; }

private:
    UartValidationResult reject(ValidationError error) noexcept;

    UartValidationConfig config_;
    bool configured_;
    std::array<char, UartValidationConfig::buffer_capacity> buffer_{};
    std::size_t size_ = 0;
    bool discarding_ = false;
    RejectionCounters counters_;
};

} // namespace motosync

#endif
