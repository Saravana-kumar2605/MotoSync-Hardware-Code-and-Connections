#ifndef MOTOSYNC_CORE_CLUSTER_SECURITY_FIRMWARE_BRIDGE_H
#define MOTOSYNC_CORE_CLUSTER_SECURITY_FIRMWARE_BRIDGE_H

#include "communication_freshness.h"

namespace motosync {

// Initial integration-test settings, subject to device measurements.
inline constexpr MonotonicMilliseconds bridge_data_ms = 2000;
inline constexpr MonotonicMilliseconds bridge_app_ms = 3000;
inline constexpr BleFreshnessDeadlines bridge_ble_deadlines{3000, 3000, 3000};

class UartBridgeFreshness {
public:
    UartBridgeFreshness(MonotonicMilliseconds data_ms, MonotonicMilliseconds app_ms) noexcept
        : vehicle_(data_ms), app_ms_(app_ms) {}

    void receive(const UartValidationResult& frame, MonotonicMilliseconds now) noexcept;
    void poll(MonotonicMilliseconds now) noexcept;
    [[nodiscard]] const Signal<UartVehicleRecord>& vehicle() const noexcept { return vehicle_.vehicle(); }
    [[nodiscard]] const Signal<UartAppRecord>& app() const noexcept { return app_; }

private:
    UartVehicleFreshness vehicle_;
    MonotonicMilliseconds app_ms_;
    detail::FreshnessClock app_clock_;
    Signal<UartAppRecord> app_;
};

struct RemoteHapticWork {
    bool cancel = false;
    std::uint8_t pulse = 0;
    std::uint8_t strength = 50;
};

// One serialized owner. Connection IDs belong to event instances, and must
// be captured before any handoff. This legacy adapter does not implement F4.
class FirmwareNavigationBridge {
public:
    explicit FirmwareNavigationBridge(BleFreshnessDeadlines deadlines) noexcept : freshness_(deadlines) {}
    [[nodiscard]] std::optional<ConnectionId> connect() noexcept;
    void disconnect(ConnectionId connection) noexcept;
    void poll(MonotonicMilliseconds now) noexcept;
    [[nodiscard]] BleFreshnessResult receive(ConnectionId connection, BlePayloadKind kind,
                                             const std::uint8_t* bytes, std::size_t size,
                                             MonotonicMilliseconds now) noexcept;
    [[nodiscard]] UartAppRecord snapshot() const noexcept;
    // The actuator owner applies cancel before pulse, if both are present.
    [[nodiscard]] RemoteHapticWork take_haptic_work() noexcept;
    [[nodiscard]] const RejectionCounters& counters() const noexcept { return counters_; }

private:
    void cancel_if_requested(const BleFreshnessResult& result) noexcept;
    void clear_trip() noexcept;

    BleFreshness freshness_;
    bool connected_ = false;
    std::array<char, 21> street_{};
    std::uint16_t eta_ = 0;
    std::uint32_t remaining_ = 0;
    RemoteHapticWork haptics_;
    RejectionCounters counters_;
};

} // namespace motosync

#endif
