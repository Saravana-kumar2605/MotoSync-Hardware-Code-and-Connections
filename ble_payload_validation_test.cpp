#include "core/cluster_security/ble_payload_validation.h"

#include <array>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

namespace {

using namespace motosync;

constexpr std::array<std::string_view, 8> kind_names{
    "Navigation", "Street", "VibrationStrength", "TestBuzz", "Trip", "Fuel", "Battery", "Unsupported",
};

std::string_view name(ValidationError error)
{
    switch (error) {
        case ValidationError::None: return "None";
        case ValidationError::InvalidLength: return "InvalidLength";
        case ValidationError::InvalidEnum: return "InvalidEnum";
        case ValidationError::OutOfRange: return "OutOfRange";
        case ValidationError::InvalidText: return "InvalidText";
        case ValidationError::UnsupportedKind: return "UnsupportedKind";
        case ValidationError::InvalidConfiguration: return "InvalidConfiguration";
        default: return "UnexpectedError";
    }
}

BleValidationOptions options_for(std::string_view policy)
{
    if (policy == "exact-telemetry") return {3, 2, true};
    if (policy == "bad-caps") return {2, 1, true};
    if (policy == "allow-controls") {
        BleValidationOptions options;
        options.reject_ascii_controls = false;
        return options;
    }
    return {};
}

bool check_fixture(const std::string& line, std::ostream& trace, unsigned case_number)
{
    std::istringstream fields(line);
    std::string kind_text, hex, policy, expected, extra;
    if (!(fields >> kind_text >> hex >> policy >> expected) || fields >> extra ||
        (policy != "default" && policy != "exact-telemetry" && policy != "bad-caps" &&
         policy != "allow-controls")) return false;

    std::size_t kind = 0;
    while (kind < kind_names.size() && kind_names[kind] != kind_text) ++kind;
    if (kind == kind_names.size()) return false;

    if (hex == "-") hex.clear();
    std::array<std::uint8_t, 32> bytes{};
    if (hex.size() % 2 != 0 || hex.size() / 2 > bytes.size()) return false;
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        unsigned value = 0;
        const char* end = hex.data() + i + 2;
        const auto result = std::from_chars(end - 2, end, value, 16);
        if (result.ec != std::errc{} || result.ptr != end) return false;
        bytes[i / 2] = static_cast<std::uint8_t>(value);
    }
    const auto actual = name(validate_ble_payload(static_cast<BlePayloadKind>(kind), bytes.data(),
                                                 hex.size() / 2, options_for(policy)));
    trace << "fixture " << case_number << ' ' << actual << '\n';
    return actual == expected;
}

bool check_generated(std::ostream& trace)
{
    std::uint32_t seed = 0x828845a1u;
    const auto next = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 24;
    };
    unsigned rejected = 0;
    for (unsigned i = 0; i < 2048; ++i) {
        const auto kind = static_cast<BlePayloadKind>(next() % kind_names.size());
        const auto size = next() % 25;
        const auto options = options_for(next() % 2 == 0 ? "default" : "exact-telemetry");
        std::array<std::uint8_t, 24> bytes{};
        for (std::size_t b = 0; b < size; ++b) bytes[b] = static_cast<std::uint8_t>(next());
        const auto error = validate_ble_payload(kind, bytes.data(), size, options);
        trace << "generated " << i << ' ' << name(error) << '\n';
        if (error != ValidationError::None) ++rejected;
    }
    std::cout << "BLE generated cases: 2048 (" << rejected << " rejected)\n";
    return rejected > 0 && rejected < 2048;
}

bool check_state_and_counters()
{
    RejectionCounters counters;
    const std::uint8_t accepted[] = {1, 200, 0};
    const std::uint8_t rejected[] = {6, 255, 255};
    unsigned dispatches = 0;
    unsigned distance = 0;
    const auto receive = [&](const std::uint8_t (&bytes)[3]) {
        if (validate_ble_payload(BlePayloadKind::Navigation, bytes, 3, {}, &counters) ==
            ValidationError::None) {
            ++dispatches;
            distance = bytes[1] | (static_cast<unsigned>(bytes[2]) << 8);
        }
    };
    receive(accepted);
    receive(rejected);
    if (dispatches != 1 || distance != 200 || counters.count(ValidationError::InvalidEnum) != 1 ||
        counters.count(ValidationError::None) != 0) return false;
    if (validate_ble_payload(BlePayloadKind::Street, nullptr, 1, {}, &counters) !=
        ValidationError::InvalidLength) return false;
    if (validate_ble_payload(static_cast<BlePayloadKind>(255), nullptr, 0, {}, &counters) !=
        ValidationError::UnsupportedKind) return false;
    for (unsigned i = 0; i <= RejectionCounters::maximum; ++i) receive(rejected);
    return dispatches == 1 && distance == 200 &&
           counters.count(ValidationError::InvalidEnum) == RejectionCounters::maximum &&
           counters.count(ValidationError::InvalidLength) == 1 &&
           counters.count(ValidationError::UnsupportedKind) == 1;
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc != 3) return EXIT_FAILURE;
    std::ifstream fixtures(argv[1]);
    std::ofstream trace(argv[2], std::ios::binary);
    if (!fixtures || !trace) return EXIT_FAILURE;
    unsigned count = 0;
    for (std::string line; std::getline(fixtures, line);) {
        if (line.empty() || line.front() == '#') continue;
        if (!check_fixture(line, trace, ++count)) {
            std::cerr << "BLE fixture failed at case " << count << '\n';
            return EXIT_FAILURE;
        }
    }
    std::cout << "BLE shared fixtures: " << count << '\n';
    if (count == 0 || !check_generated(trace) || !check_state_and_counters()) return EXIT_FAILURE;
    trace.close();
    return trace ? EXIT_SUCCESS : EXIT_FAILURE;
}
