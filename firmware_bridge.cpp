#include "firmware_bridge.h"

#include <utility>

namespace motosync {
namespace {

std::uint32_t read_little_endian(const std::uint8_t* bytes, std::size_t count) noexcept
{
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < count; ++i) value |= std::uint32_t{bytes[i]} << (8 * i);
    return value;
}

} // namespace

void UartBridgeFreshness::receive(const UartValidationResult& frame, MonotonicMilliseconds now) noexcept
{
    if (frame.error != ValidationError::None || (!frame.record && !frame.app)) return;
    poll(now);
    if (frame.record) (void)vehicle_.receive(frame, now);
    if (!frame.app || app_ms_ <= 0) return;
    if (app_clock_.observe(now) == FreshnessOutcome::Applied) {
        app_ = {*frame.app, static_cast<std::uint64_t>(now), SignalStatus::Valid};
    } else {
        app_ = {};
    }
}

void UartBridgeFreshness::poll(MonotonicMilliseconds now) noexcept
{
    (void)vehicle_.poll(now);
    if (app_clock_.observe(now) != FreshnessOutcome::Applied) {
        app_ = {};
    } else if (app_.is_valid() && static_cast<std::uint64_t>(now) - app_.timestamp_ms >=
                                      static_cast<std::uint64_t>(app_ms_)) {
        app_.status = SignalStatus::Stale;
    }
}

std::optional<ConnectionId> FirmwareNavigationBridge::connect() noexcept
{
    const auto connection = freshness_.connect();
    if (connection) connected_ = true;
    return connection;
}

void FirmwareNavigationBridge::clear_trip() noexcept
{
    eta_ = 0;
    remaining_ = 0;
}

void FirmwareNavigationBridge::cancel_if_requested(const BleFreshnessResult& result) noexcept
{
    if (result.cancel_remote_haptics) {
        haptics_.cancel = true;
        haptics_.pulse = 0;
        clear_trip();
    }
}

void FirmwareNavigationBridge::disconnect(ConnectionId connection) noexcept
{
    const auto result = freshness_.disconnect(connection);
    if (result.outcome != FreshnessOutcome::Applied) return;
    cancel_if_requested(result);
    connected_ = false;
    street_ = {};
    clear_trip();
}

void FirmwareNavigationBridge::poll(MonotonicMilliseconds now) noexcept
{
    const auto result = freshness_.poll(now);
    cancel_if_requested(result);
    if (result.outcome != FreshnessOutcome::Applied) {
        street_ = {};
        clear_trip();
    }
}

BleFreshnessResult FirmwareNavigationBridge::receive(ConnectionId connection, BlePayloadKind kind,
                                                    const std::uint8_t* bytes, std::size_t size,
                                                    MonotonicMilliseconds now) noexcept
{
    const auto result = freshness_.receive(connection, kind, bytes, size, now);
    cancel_if_requested(result);
    if (result.outcome == FreshnessOutcome::RejectedPayload) counters_.record(result.validation_error);
    if (result.outcome == FreshnessOutcome::InvalidTime || result.outcome == FreshnessOutcome::ClockRegression) {
        street_ = {};
        clear_trip();
    }
    if (result.outcome != FreshnessOutcome::Applied) return result;
    switch (kind) {
        case BlePayloadKind::Navigation:
            if (!freshness_.navigation().is_valid()) {
                street_ = {};
                clear_trip();
            }
            break;
        case BlePayloadKind::Street: {
            // Preserve the pinned dashboard's ASCII sanitization. Keep the
            // accepted street within this connection across transient expiry.
            street_ = {};
            std::size_t out = 0;
            for (std::size_t i = 0; i < size; ++i) {
                const auto byte = bytes[i];
                if (byte >= 0x20 && byte <= 0x7e) street_[out++] = static_cast<char>(byte);
                else if (byte >= 0xc0) street_[out++] = '?';
            }
            break;
        }
        case BlePayloadKind::Trip:
            if (freshness_.navigation().is_valid()) {
                eta_ = static_cast<std::uint16_t>(read_little_endian(bytes, 2));
                remaining_ = read_little_endian(bytes + 2, 4);
            }
            break;
        case BlePayloadKind::VibrationStrength: haptics_.strength = bytes[0]; break;
        case BlePayloadKind::TestBuzz: haptics_.pulse = bytes[0]; break;
        default: break;
    }
    return result;
}

UartAppRecord FirmwareNavigationBridge::snapshot() const noexcept
{
    UartAppRecord snapshot{};
    snapshot.ble_connected = connected_;
    snapshot.direction = 255;
    snapshot.buzz = haptics_.strength;
    if (freshness_.navigation().is_valid()) {
        snapshot.direction = freshness_.navigation().value.direction;
        snapshot.distance = freshness_.navigation().value.distance_m;
        snapshot.eta = eta_;
        snapshot.remaining = remaining_;
        snapshot.street = street_;
    }
    return snapshot;
}

RemoteHapticWork FirmwareNavigationBridge::take_haptic_work() noexcept
{
    return {std::exchange(haptics_.cancel, false), std::exchange(haptics_.pulse, 0), haptics_.strength};
}

} // namespace motosync
