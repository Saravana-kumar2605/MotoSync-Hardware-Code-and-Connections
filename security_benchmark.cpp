#include "core/cluster_security/ble_device_access.h"
#include "core/cluster_security/communication_freshness.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string_view>

namespace {

using namespace motosync;
using Clock = std::chrono::steady_clock;
constexpr unsigned trials = 5;
constexpr BondIdentity identity{{1}};
constexpr BleLinkEvidence enrolled{identity, true, true, true, true};
constexpr BleLinkEvidence unknown{BondIdentity{{2}}, true, true, true, true};

class Storage final : public BleDeviceStorage {
public:
    bool load(BleDeviceRegistry& out) noexcept override { out = {}; return true; }
    bool replace(const BleDeviceRegistry&) noexcept override { return true; }
};

template <typename Operation>
void measure(const char* label, std::uint64_t iterations, Operation operation)
{
    std::array<double, trials> times{};
    std::uint64_t checksum = 0;
    for (std::uint64_t i = 0; i < iterations / 20; ++i) checksum += operation(i);
    for (unsigned trial = 0; trial < trials; ++trial) {
        const auto start = Clock::now();
        const auto offset = iterations / 20 + trial * iterations;
        for (std::uint64_t i = 0; i < iterations; ++i) checksum += operation(offset + i);
        const auto elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start).count();
        times[trial] = elapsed / static_cast<double>(iterations);
    }
    std::sort(times.begin(), times.end());
    std::cout << label << '\t' << iterations << '\t' << times[trials / 2] << '\t'
              << times.front() << '\t' << times.back() << '\t' << checksum << '\n';
}

} // namespace

int main()
{
    constexpr std::uint8_t navigation[]{1, 40, 0};
    constexpr std::uint8_t street[]{'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j',
                                    'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r', 0xc3, 0xa9};
    constexpr std::string_view record = "DATA,1.2,-2,3,4,5,6,25.1,80,-39.1,12,20,1,0,200,50,1,1\n";
    UartRecordValidator uart(UartValidationConfig{'\n', 4095});
    BleFreshness receive({5, 6, 7});
    BleFreshness poll({5, 6, 7});
    const auto rx_id = receive.connect();
    const auto poll_id = poll.connect();
    Storage storage;
    BleDeviceAccess auth(storage);
    if (!rx_id || !poll_id || auth.restore() != DeviceAccessResult::Applied ||
        auth.enroll(enrolled, OwnerApproval::Granted) != DeviceAccessResult::Applied ||
        poll.receive(*poll_id, BlePayloadKind::Navigation, navigation, sizeof(navigation), 0).outcome !=
            FreshnessOutcome::Applied || !uart.configured()) return EXIT_FAILURE;

    std::cout << std::fixed << std::setprecision(2)
              << "operation\titerations/trial\tmedian ns\tmin ns\tmax ns\tchecksum\n";
    measure("BLE validate (navigation/street)", 2'000'000, [&](std::uint64_t i) {
        return i % 2 == 0
            ? 1 + static_cast<unsigned>(validate_ble_payload(BlePayloadKind::Navigation, navigation, sizeof(navigation)))
            : 1 + static_cast<unsigned>(validate_ble_payload(BlePayloadKind::Street, street, sizeof(street)));
    });
    measure("UART parse (one complete record)", 200'000, [&](std::uint64_t) {
        UartValidationResult result;
        for (char ch : record) result = uart.push(ch);
        return result.record ? result.record->fuel_raw : 0u;
    });
    measure("F2 navigation update (includes F1)", 1'000'000, [&](std::uint64_t i) {
        const auto result = receive.receive(*rx_id, BlePayloadKind::Navigation, navigation, sizeof(navigation),
                                            static_cast<MonotonicMilliseconds>(i));
        return 1 + static_cast<unsigned>(result.outcome) + result.cancel_remote_haptics;
    });
    measure("F2 poll (steady state)", 1'000'000, [&](std::uint64_t i) {
        const auto result = poll.poll(static_cast<MonotonicMilliseconds>(i));
        return 1 + static_cast<unsigned>(result.outcome) + result.cancel_remote_haptics;
    });
    measure("F4 authorization (enrolled/unknown)", 2'000'000, [&](std::uint64_t i) {
        return 1 + static_cast<unsigned>(auth.authorize(i % 2 == 0 ? enrolled : unknown));
    });
    std::cout << "UART fixture bytes\t" << record.size() << '\n'
              << "UART assembly buffer bytes\t" << UartValidationConfig::buffer_capacity << '\n'
              << "sizeof RejectionCounters\t" << sizeof(RejectionCounters) << '\n'
              << "sizeof UartRecordValidator\t" << sizeof(UartRecordValidator) << '\n'
              << "sizeof UartVehicleFreshness\t" << sizeof(UartVehicleFreshness) << '\n'
              << "sizeof BleFreshness\t" << sizeof(BleFreshness) << '\n'
              << "sizeof BleDeviceRegistry\t" << sizeof(BleDeviceRegistry) << '\n'
              << "sizeof BleDeviceAccess\t" << sizeof(BleDeviceAccess) << '\n';
}
