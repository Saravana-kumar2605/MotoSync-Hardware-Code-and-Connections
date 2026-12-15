#include "core/interfaces/signal.h"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <type_traits>

using motosync::Signal;
using motosync::SignalStatus;

static_assert(std::is_same_v<decltype(Signal<int>::timestamp_ms), std::uint64_t>);

int main()
{
    int failures = 0;
    const auto check = [&failures](bool passed, const char* description) {
        if (!passed) {
            std::cerr << "FAIL: " << description << '\n';
            ++failures;
        }
    };

    const Signal<int> default_signal;
    check(default_signal.value == 0, "default integer value is zero");
    check(default_signal.timestamp_ms == 0, "default timestamp is zero");
    check(default_signal.status == SignalStatus::Unavailable, "default status is Unavailable");
    check(!default_signal.is_valid(), "default signal is not marked Valid");

    constexpr std::uint64_t timestamp = 0x1'0000'0001ULL;
    const Signal<double> voltage{12.5, timestamp, SignalStatus::Valid};
    check(voltage.value == 12.5, "floating-point reading is preserved");
    check(voltage.timestamp_ms == timestamp, "timestamp above 32 bits is preserved");
    check(voltage.is_valid(), "Valid reading is usable");

    const Signal<int> count{-17, 0, SignalStatus::Valid};
    check(count.value == -17, "signed integer reading is preserved");
    check(count.is_valid(), "Valid status accepts a timestamp of zero");

    const struct {
        SignalStatus status;
        bool valid;
        const char* description;
    } status_cases[] = {
        {SignalStatus::Unavailable, false, "Unavailable"},
        {SignalStatus::Valid, true, "Valid"},
        {SignalStatus::Invalid, false, "Invalid"},
        {SignalStatus::Stale, false, "Stale"},
        {SignalStatus::Fault, false, "Fault"},
    };
    for (const auto& test_case : status_cases) {
        const Signal<int> signal{42, timestamp, test_case.status};
        check(signal.status == test_case.status, test_case.description);
        check(signal.is_valid() == test_case.valid, test_case.description);
    }

    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
