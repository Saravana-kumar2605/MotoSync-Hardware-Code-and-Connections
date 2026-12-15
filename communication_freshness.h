#ifndef MOTOSYNC_CORE_CLUSTER_SECURITY_COMMUNICATION_FRESHNESS_H
#define MOTOSYNC_CORE_CLUSTER_SECURITY_COMMUNICATION_FRESHNESS_H

#include "ble_payload_validation.h"
#include "../interfaces/signal.h"
#include "uart_record_validation.h"

#include <optional>

namespace motosync {

// Times are nonnegative signed 64-bit milliseconds on one monotonic clock.
using MonotonicMilliseconds = std::int64_t;
using ConnectionId = std::int64_t;

struct BleFreshnessDeadlines {
    MonotonicMilliseconds navigation_ms;
    MonotonicMilliseconds fuel_ms;
    MonotonicMilliseconds battery_ms;
};

struct NavigationReading {
    std::uint8_t direction;
    std::uint16_t distance_m;
};

struct FuelReading {
    std::uint8_t percent;
    std::uint16_t range_km;
};

enum class FreshnessOutcome {
    Applied,
    WrongConnection,
    RejectedPayload,
    InvalidTime,
    ClockRegression,
    InvalidConfiguration,
    NoSample,
};

struct BleFreshnessResult {
    FreshnessOutcome outcome;
    // Deliver to the local haptic layer before dispatching new accepted work.
    bool cancel_remote_haptics = false;
    BlePayloadError validation_error = BlePayloadError::None;
};

namespace detail {

class FreshnessClock {
public:
    [[nodiscard]] FreshnessOutcome observe(MonotonicMilliseconds now_ms) noexcept;

private:
    MonotonicMilliseconds last_ms_ = 0;
};

} // namespace detail

// Give one serialized adapter ownership of this tracker, its callbacks and poll.
class BleFreshness {
public:
    explicit BleFreshness(BleFreshnessDeadlines deadlines, BleValidationOptions validation = {}) noexcept;
    BleFreshness(const BleFreshness&) = delete;
    BleFreshness& operator=(const BleFreshness&) = delete;

    // Capture the returned local ID with the connection instance. A second
    // connection can open only after disconnecting the current instance.
    [[nodiscard]] std::optional<ConnectionId> connect() noexcept;
    [[nodiscard]] BleFreshnessResult disconnect(ConnectionId connection) noexcept;
    [[nodiscard]] BleFreshnessResult poll(MonotonicMilliseconds now_ms) noexcept;
    [[nodiscard]] BleFreshnessResult receive(ConnectionId connection, BlePayloadKind kind,
                                             const std::uint8_t* data, std::size_t size,
                                             MonotonicMilliseconds now_ms) noexcept;

    [[nodiscard]] const Signal<NavigationReading>& navigation() const noexcept { return navigation_; }
    [[nodiscard]] const Signal<FuelReading>& fuel() const noexcept { return fuel_; }
    // The existing battery wire integer represents tenths of a volt.
    [[nodiscard]] const Signal<std::uint16_t>& battery_decivolts() const noexcept { return battery_; }

private:
    bool clear_remote_haptics() noexcept;
    bool invalidate_ble() noexcept;
    [[nodiscard]] bool is_current(ConnectionId connection) const noexcept;

    BleFreshnessDeadlines deadlines_;
    BleValidationOptions validation_;
    bool configured_;
    detail::FreshnessClock clock_;
    ConnectionId last_connection_ = 0;
    ConnectionId current_connection_ = 0;
    // An accepted navigation update or test buzz may have scheduled remote work.
    bool remote_haptics_pending_ = false;
    Signal<NavigationReading> navigation_;
    Signal<FuelReading> fuel_;
    Signal<std::uint16_t> battery_;
};

// A separate receiver and time watermark for accepted F1 UART aggregates.
class UartVehicleFreshness {
public:
    explicit UartVehicleFreshness(MonotonicMilliseconds deadline_ms) noexcept;

    [[nodiscard]] FreshnessOutcome receive(const UartValidationResult& result,
                                           MonotonicMilliseconds now_ms) noexcept;
    [[nodiscard]] FreshnessOutcome poll(MonotonicMilliseconds now_ms) noexcept;
    [[nodiscard]] const Signal<UartVehicleRecord>& vehicle() const noexcept { return vehicle_; }

private:
    MonotonicMilliseconds deadline_ms_;
    detail::FreshnessClock clock_;
    Signal<UartVehicleRecord> vehicle_;
};

} // namespace motosync

#endif
