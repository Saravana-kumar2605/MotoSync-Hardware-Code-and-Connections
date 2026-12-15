#include "core/cluster_security/communication_freshness.h"

#include <charconv>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>

namespace {

using namespace motosync;

// These timings exercise boundaries on the host. They are not deployment values.
constexpr BleFreshnessDeadlines host_deadlines{5, 6, 7};

struct FakeClock {
    MonotonicMilliseconds now = 0;
};

struct FakeHapticSink {
    bool queued = false;
    unsigned cancellations = 0;

    void apply(const BleFreshnessResult& result)
    {
        if (result.cancel_remote_haptics) {
            queued = false;
            ++cancellations;
        }
    }
};

const char* name(FreshnessOutcome outcome)
{
    switch (outcome) {
        case FreshnessOutcome::Applied: return "Applied";
        case FreshnessOutcome::WrongConnection: return "WrongConnection";
        case FreshnessOutcome::RejectedPayload: return "RejectedPayload";
        case FreshnessOutcome::InvalidTime: return "InvalidTime";
        case FreshnessOutcome::ClockRegression: return "ClockRegression";
        case FreshnessOutcome::InvalidConfiguration: return "InvalidConfiguration";
        case FreshnessOutcome::NoSample: return "NoSample";
    }
    return "UnexpectedOutcome";
}

const char* name(BlePayloadError error)
{
    switch (error) {
        case BlePayloadError::None: return "None";
        case BlePayloadError::InvalidEnum: return "InvalidEnum";
        case BlePayloadError::InvalidLength: return "InvalidLength";
        case BlePayloadError::UnsupportedKind: return "UnsupportedKind";
        default: return "UnexpectedValidationError";
    }
}

const char* name(SignalStatus status)
{
    switch (status) {
        case SignalStatus::Unavailable: return "Unavailable";
        case SignalStatus::Valid: return "Valid";
        case SignalStatus::Stale: return "Stale";
        case SignalStatus::Fault: return "Fault";
        case SignalStatus::Invalid: return "Invalid";
    }
    return "UnexpectedStatus";
}

std::string value_string(NavigationReading value)
{
    return std::to_string(value.direction) + ',' + std::to_string(value.distance_m);
}

std::string value_string(FuelReading value)
{
    return std::to_string(value.percent) + ',' + std::to_string(value.range_km);
}

std::string value_string(std::uint16_t value)
{
    return std::to_string(value);
}

template <typename T>
std::string snapshot(const Signal<T>& signal)
{
    if (signal.status == SignalStatus::Unavailable && signal.timestamp_ms == 0) return "-";
    return std::string(name(signal.status)) + ':' + std::to_string(signal.timestamp_ms) + ':' +
           value_string(signal.value);
}

constexpr std::array<std::string_view, 8> kind_names{
    "Navigation", "Street", "VibrationStrength", "TestBuzz", "Trip", "Fuel", "Battery", "Unsupported",
};

struct BleScenario {
    BleFreshness tracker{host_deadlines};
    FakeClock clock;
    FakeHapticSink haptics;
    std::array<ConnectionId, 3> connections{};

    bool run(const std::string& line, std::ostream& trace)
    {
        std::istringstream input(line);
        std::array<std::string, 13> f;
        for (auto& field : f) {
            if (!(input >> field)) return false;
        }
        std::string extra;
        if (input >> extra) return false;

        const auto slot = f[1] == "-" ? connections.size() : static_cast<std::size_t>(f[1][0] - 'A');
        if (f[0] != "poll" && (f[1].size() != 1 || slot >= connections.size())) return false;
        if (f[2] != "-") {
            const auto end = f[2].data() + f[2].size();
            const auto parsed = std::from_chars(f[2].data(), end, clock.now);
            if (parsed.ec != std::errc{} || parsed.ptr != end) return false;
        }

        BleFreshnessResult result{FreshnessOutcome::Applied};
        const char* connection_outcome = nullptr;
        bool queue_work = false;
        if (f[0] == "connect") {
            const auto connection = tracker.connect();
            if (connection) connections[slot] = *connection;
            else connection_outcome = "ConnectRejected";
        } else if (f[0] == "disconnect") {
            result = tracker.disconnect(connections[slot]);
        } else if (f[0] == "poll") {
            result = tracker.poll(clock.now);
        } else if (f[0] == "rx") {
            std::size_t kind = 0;
            while (kind < kind_names.size() && kind_names[kind] != f[3]) ++kind;
            if (kind == kind_names.size()) return false;
            const auto hex = f[4] == "-" ? std::string_view{} : std::string_view(f[4]);
            std::array<std::uint8_t, 20> bytes{};
            if (hex.size() % 2 != 0 || hex.size() / 2 > bytes.size()) return false;
            for (std::size_t i = 0; i < hex.size(); i += 2) {
                unsigned byte = 0;
                const auto end = hex.data() + i + 2;
                const auto parsed = std::from_chars(end - 2, end, byte, 16);
                if (parsed.ec != std::errc{} || parsed.ptr != end) return false;
                bytes[i / 2] = static_cast<std::uint8_t>(byte);
            }
            const auto payload_kind = static_cast<BlePayloadKind>(kind);
            result = tracker.receive(connections[slot], payload_kind, bytes.data(), hex.size() / 2, clock.now);
            queue_work = result.outcome == FreshnessOutcome::Applied &&
                         ((payload_kind == BlePayloadKind::Navigation && bytes[0] != 255) ||
                          payload_kind == BlePayloadKind::TestBuzz);
        } else {
            return false;
        }

        haptics.apply(result);
        if (queue_work) haptics.queued = true;
        const std::array<std::string, 8> actual{
            connection_outcome ? connection_outcome : name(result.outcome), name(result.validation_error),
            std::to_string(result.cancel_remote_haptics), snapshot(tracker.navigation()),
            snapshot(tracker.fuel()), snapshot(tracker.battery_decivolts()), std::to_string(haptics.queued),
            std::to_string(haptics.cancellations),
        };
        for (std::size_t i = 0; i < actual.size(); ++i) {
            trace << (i == 0 ? "" : "\t") << actual[i];
            if (actual[i] != f[i + 5]) return false;
        }
        trace << '\n';
        return true;
    }
};

bool check_uart_isolation()
{
    // LF, timings and ADC maximum are synthetic host-test settings.
    UartRecordValidator parser(UartValidationConfig{'\n', 4095});
    UartVehicleFreshness uart(8);
    BleFreshness ble(host_deadlines);
    FakeClock clock;
    unsigned checks = 0;
    bool passed = true;
    const auto expect = [&](bool condition, const char* description) {
        ++checks;
        if (!condition) {
            passed = false;
            std::cerr << "UART freshness failed: " << description << '\n';
        }
    };
    const auto feed = [&](std::string_view bytes) {
        auto outcome = FreshnessOutcome::NoSample;
        for (char byte : bytes) outcome = uart.receive(parser.push(byte), clock.now);
        return outcome;
    };

    expect(uart.vehicle().status == SignalStatus::Unavailable, "default unavailable");
    expect(feed("DATA,0,0,0,0,0,0,0,0,0,0,0,0,0,42,1,1,1") == FreshnessOutcome::NoSample &&
           uart.vehicle().status == SignalStatus::Unavailable, "incomplete record cannot publish");
    expect(feed("\n") == FreshnessOutcome::Applied && uart.vehicle().is_valid() &&
           uart.vehicle().timestamp_ms == 0 && uart.vehicle().value.fuel_raw == 42,
           "F1-validated aggregate at time zero");
    const auto connection = ble.connect();
    if (!connection) return false;
    const std::uint8_t fuel[] = {100, 20, 0};
    clock.now = 2;
    expect(ble.receive(*connection, BlePayloadKind::Fuel, fuel, sizeof(fuel), clock.now).outcome ==
           FreshnessOutcome::Applied && uart.vehicle().value.fuel_raw == 42 && uart.vehicle().timestamp_ms == 0,
           "BLE fuel cannot update UART vehicle state");
    clock.now = 3;
    expect(ble.disconnect(*connection).outcome == FreshnessOutcome::Applied &&
           ble.fuel().status == SignalStatus::Unavailable && uart.vehicle().is_valid(),
           "BLE disconnect invalidates BLE alone");
    clock.now = 7;
    expect(feed("DATA,0\n") == FreshnessOutcome::RejectedPayload && uart.vehicle().is_valid() &&
           uart.vehicle().timestamp_ms == 0 && uart.vehicle().value.fuel_raw == 42,
           "malformed UART record preserves state and timestamp");
    expect(uart.poll(clock.now) == FreshnessOutcome::Applied && uart.vehicle().is_valid(), "before deadline");
    clock.now = 8;
    expect(uart.poll(clock.now) == FreshnessOutcome::Applied && uart.vehicle().status == SignalStatus::Stale,
           "exact deadline");
    clock.now = 9;
    expect(uart.poll(clock.now) == FreshnessOutcome::Applied && uart.vehicle().status == SignalStatus::Stale,
           "after deadline");
    expect(feed("DATA,0,0,0,0,0,0,0,0,0,0,0,0,0,30,1,1,1\n") == FreshnessOutcome::Applied &&
           uart.vehicle().is_valid() && uart.vehicle().timestamp_ms == 9 && uart.vehicle().value.fuel_raw == 30,
           "new data recovers stale UART");
    expect(uart.poll(8) == FreshnessOutcome::ClockRegression &&
           uart.vehicle().status == SignalStatus::Unavailable, "UART clock regression invalidates");
    expect(uart.poll(-1) == FreshnessOutcome::InvalidTime && uart.vehicle().status == SignalStatus::Unavailable,
           "negative UART clock invalidates");
    std::cout << "UART freshness checks: " << checks << '\n';
    return passed;
}

bool check_configuration()
{
    BleFreshness no_navigation({0, 6, 7});
    BleFreshness negative_battery({5, 6, -1});
    BleFreshness invalid_ble(host_deadlines, {2, 2, true});
    UartVehicleFreshness invalid_uart(0);
    BleFreshness full_deadlines({std::numeric_limits<MonotonicMilliseconds>::max(), 6, 7});
    const auto full_connection = full_deadlines.connect();
    const std::uint8_t navigation[] = {1, 0, 0};
    return !no_navigation.connect() && no_navigation.poll(0).outcome == FreshnessOutcome::InvalidConfiguration &&
           !negative_battery.connect() && !invalid_ble.connect() &&
           invalid_uart.poll(0) == FreshnessOutcome::InvalidConfiguration && full_connection &&
           full_deadlines.receive(*full_connection, BlePayloadKind::Navigation, navigation,
                                  sizeof(navigation), 0).outcome == FreshnessOutcome::Applied &&
           full_deadlines.poll(std::numeric_limits<MonotonicMilliseconds>::max()).cancel_remote_haptics &&
           full_deadlines.navigation().status == SignalStatus::Stale;
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc != 3) return EXIT_FAILURE;
    std::ifstream fixtures(argv[1]);
    std::ofstream trace(argv[2], std::ios::binary);
    if (!fixtures || !trace) return EXIT_FAILURE;

    BleScenario scenario;
    unsigned cases = 0;
    for (std::string line; std::getline(fixtures, line);) {
        if (line.empty() || line.front() == '#') continue;
        ++cases;
        if (!scenario.run(line, trace)) {
            std::cerr << "BLE freshness fixture failed at event " << cases << '\n';
            return EXIT_FAILURE;
        }
    }
    trace.close();
    std::cout << "BLE freshness shared events: " << cases << '\n';
    if (!check_configuration()) {
        std::cerr << "Freshness configuration checks failed\n";
        return EXIT_FAILURE;
    }
    return cases > 0 && trace && check_uart_isolation() ? EXIT_SUCCESS : EXIT_FAILURE;
}
