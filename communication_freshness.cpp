#include "communication_freshness.h"

#include <limits>
#include <utility>

namespace motosync {
namespace {

constexpr std::uint8_t navigation_off = 255;
constexpr std::uint8_t fuel_fault = 255;

std::uint16_t read_u16_le(const std::uint8_t* bytes) noexcept
{
    return static_cast<std::uint16_t>(bytes[0] | (static_cast<unsigned>(bytes[1]) << 8));
}

template <typename T>
bool expire(Signal<T>& signal, std::uint64_t now_ms, MonotonicMilliseconds deadline_ms) noexcept
{
    // The clock gate guarantees now >= any timestamp on this tracker.
    const bool has_fresh_report = signal.is_valid() || signal.status == SignalStatus::Fault;
    if (has_fresh_report && now_ms - signal.timestamp_ms >= static_cast<std::uint64_t>(deadline_ms)) {
        signal.status = SignalStatus::Stale;
        return true;
    }
    return false;
}

} // namespace

FreshnessOutcome detail::FreshnessClock::observe(MonotonicMilliseconds now_ms) noexcept
{
    if (now_ms < 0) return FreshnessOutcome::InvalidTime;
    if (now_ms < last_ms_) return FreshnessOutcome::ClockRegression;
    last_ms_ = now_ms;
    return FreshnessOutcome::Applied;
}

BleFreshness::BleFreshness(BleFreshnessDeadlines deadlines, BleValidationOptions validation) noexcept
    : deadlines_(deadlines), validation_(validation),
      configured_(deadlines.navigation_ms > 0 && deadlines.fuel_ms > 0 && deadlines.battery_ms > 0 &&
                  validation.fuel_max_bytes >= 3 && validation.battery_max_bytes >= 2)
{
}

std::optional<ConnectionId> BleFreshness::connect() noexcept
{
    if (!configured_ || current_connection_ != 0 ||
        last_connection_ == std::numeric_limits<ConnectionId>::max()) return std::nullopt;
    current_connection_ = ++last_connection_;
    return current_connection_;
}

bool BleFreshness::is_current(ConnectionId connection) const noexcept
{
    return current_connection_ != 0 && current_connection_ == connection;
}

bool BleFreshness::clear_remote_haptics() noexcept
{
    return std::exchange(remote_haptics_pending_, false);
}

bool BleFreshness::invalidate_ble() noexcept
{
    navigation_ = {};
    fuel_ = {};
    battery_ = {};
    return clear_remote_haptics();
}

BleFreshnessResult BleFreshness::disconnect(ConnectionId connection) noexcept
{
    if (!is_current(connection)) return {FreshnessOutcome::WrongConnection};
    current_connection_ = 0;
    return {FreshnessOutcome::Applied, invalidate_ble()};
}

BleFreshnessResult BleFreshness::poll(MonotonicMilliseconds now_ms) noexcept
{
    if (!configured_) return {FreshnessOutcome::InvalidConfiguration};
    const auto outcome = clock_.observe(now_ms);
    if (outcome != FreshnessOutcome::Applied) return {outcome, invalidate_ble()};

    const auto now = static_cast<std::uint64_t>(now_ms);
    expire(fuel_, now, deadlines_.fuel_ms);
    expire(battery_, now, deadlines_.battery_ms);
    const bool navigation_expired = expire(navigation_, now, deadlines_.navigation_ms);
    return {outcome, navigation_expired && clear_remote_haptics()};
}

BleFreshnessResult BleFreshness::receive(ConnectionId connection, BlePayloadKind kind,
                                         const std::uint8_t* data, std::size_t size,
                                         MonotonicMilliseconds now_ms) noexcept
{
    if (!is_current(connection)) return {FreshnessOutcome::WrongConnection};
    const auto error = validate_ble_payload(kind, data, size, validation_);
    if (error != BlePayloadError::None) return {FreshnessOutcome::RejectedPayload, false, error};

    auto result = poll(now_ms);
    if (result.outcome != FreshnessOutcome::Applied) return result;
    const auto now = static_cast<std::uint64_t>(now_ms);
    switch (kind) {
        case BlePayloadKind::Navigation:
            if (data[0] == navigation_off) {
                navigation_ = {};
                if (clear_remote_haptics()) result.cancel_remote_haptics = true;
            } else {
                navigation_ = {{data[0], read_u16_le(data + 1)}, now, SignalStatus::Valid};
                remote_haptics_pending_ = true;
            }
            break;
        case BlePayloadKind::Fuel:
            fuel_ = {{data[0], read_u16_le(data + 1)}, now,
                     data[0] == fuel_fault ? SignalStatus::Fault : SignalStatus::Valid};
            break;
        case BlePayloadKind::Battery:
            battery_ = {read_u16_le(data), now, SignalStatus::Valid};
            break;
        case BlePayloadKind::TestBuzz:
            remote_haptics_pending_ = true;
            break;
        default:
            break;
    }
    return result;
}

UartVehicleFreshness::UartVehicleFreshness(MonotonicMilliseconds deadline_ms) noexcept
    : deadline_ms_(deadline_ms)
{
}

FreshnessOutcome UartVehicleFreshness::receive(const UartValidationResult& result,
                                              MonotonicMilliseconds now_ms) noexcept
{
    if (!result.record || result.error != ValidationError::None) {
        return result.error == ValidationError::None ? FreshnessOutcome::NoSample
                                                     : FreshnessOutcome::RejectedPayload;
    }
    const auto outcome = poll(now_ms);
    if (outcome == FreshnessOutcome::Applied) {
        vehicle_ = {*result.record, static_cast<std::uint64_t>(now_ms), SignalStatus::Valid};
    }
    return outcome;
}

FreshnessOutcome UartVehicleFreshness::poll(MonotonicMilliseconds now_ms) noexcept
{
    if (deadline_ms_ <= 0) return FreshnessOutcome::InvalidConfiguration;
    const auto outcome = clock_.observe(now_ms);
    if (outcome == FreshnessOutcome::Applied) {
        expire(vehicle_, static_cast<std::uint64_t>(now_ms), deadline_ms_);
    } else {
        vehicle_ = {};
    }
    return outcome;
}

} // namespace motosync
