#ifndef MOTOSYNC_CORE_INTERFACES_SIGNAL_H
#define MOTOSYNC_CORE_INTERFACES_SIGNAL_H

#include <cstdint>

namespace motosync {

/// Quality assigned to a signal by its producer or validator.
enum class SignalStatus {
    Unavailable, ///< No reading is available.
    Valid,       ///< The reading is marked usable as current data.
    Invalid,     ///< A reading arrived but failed validation.
    Stale,       ///< A prior reading has aged beyond its allowed lifetime.
    Fault,       ///< The signal source has a detected or reported fault.
};

template <typename T>
struct Signal {
    /// Stored reading. Treat it as current data only when status is Valid.
    T value{};

    /// When the reading was sampled, in milliseconds on the caller's monotonic clock.
    /// Zero is a possible clock reading. Status indicates availability.
    std::uint64_t timestamp_ms{0};

    /// Assigned quality of the reading. A default signal has no reading.
    SignalStatus status{SignalStatus::Unavailable};

    /// Check the assigned status without evaluating the timestamp.
    [[nodiscard]] constexpr bool is_valid() const noexcept
    {
        return status == SignalStatus::Valid;
    }
};

} // namespace motosync

#endif // MOTOSYNC_CORE_INTERFACES_SIGNAL_H
