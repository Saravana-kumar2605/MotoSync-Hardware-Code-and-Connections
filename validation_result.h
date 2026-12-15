#ifndef MOTOSYNC_CORE_CLUSTER_SECURITY_VALIDATION_RESULT_H
#define MOTOSYNC_CORE_CLUSTER_SECURITY_VALIDATION_RESULT_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace motosync {

enum class ValidationError {
    None,
    InvalidLength,
    InvalidEnum,
    OutOfRange,
    InvalidText,
    UnsupportedKind,
    InvalidPrefix,
    InvalidFieldCount,
    InvalidNumber,
    OversizedRecord,
    IncompleteRecord,
    InvalidConfiguration,
};

// One saturating counter per input rejection reason. No payload data is stored.
class RejectionCounters {
public:
    static constexpr auto maximum = std::numeric_limits<std::uint16_t>::max();

    void record(ValidationError error) noexcept
    {
        const auto index = static_cast<std::size_t>(error);
        if (index != 0 && index < counts_.size() && counts_[index] < maximum) {
            ++counts_[index];
        }
    }

    [[nodiscard]] std::uint16_t count(ValidationError error) const noexcept
    {
        const auto index = static_cast<std::size_t>(error);
        return index < counts_.size() ? counts_[index] : 0;
    }

private:
    // InvalidConfiguration is an adapter error and is excluded from input counts.
    std::array<std::uint16_t, static_cast<std::size_t>(ValidationError::InvalidConfiguration)> counts_{};
};

} // namespace motosync

#endif
