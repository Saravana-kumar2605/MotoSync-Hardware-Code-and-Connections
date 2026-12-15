#include "ble_payload_validation.h"

#include <limits>

namespace motosync {
namespace {

struct PayloadShape {
    BlePayloadKind kind;
    std::size_t min_size;
    std::size_t max_size;
};

constexpr PayloadShape shapes[] = {
    {BlePayloadKind::Navigation, 3, 3},
    {BlePayloadKind::Street, 0, 20},
    {BlePayloadKind::VibrationStrength, 1, 1},
    {BlePayloadKind::TestBuzz, 1, 1},
    {BlePayloadKind::Trip, 6, 6},
    {BlePayloadKind::Fuel, 3, std::numeric_limits<std::size_t>::max()},
    {BlePayloadKind::Battery, 2, std::numeric_limits<std::size_t>::max()},
};

std::uint32_t read_u32_le(const std::uint8_t* bytes) noexcept
{
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        value |= static_cast<std::uint32_t>(bytes[i]) << (8 * i);
    }
    return value;
}

bool valid_street(const std::uint8_t* data, std::size_t size, bool reject_ascii_controls) noexcept
{
    std::size_t i = 0;
    while (i < size) {
        const auto first = data[i++];
        if (first < 0x80) {
            if (reject_ascii_controls && (first < 0x20 || first == 0x7f)) return false;
            continue;
        }

        unsigned remaining;
        std::uint32_t value;
        std::uint32_t minimum;
        if (first >= 0xc2 && first <= 0xdf) {
            remaining = 1;
            value = first & 0x1f;
            minimum = 0x80;
        } else if (first >= 0xe0 && first <= 0xef) {
            remaining = 2;
            value = first & 0x0f;
            minimum = 0x800;
        } else if (first >= 0xf0 && first <= 0xf4) {
            remaining = 3;
            value = first & 0x07;
            minimum = 0x10000;
        } else {
            return false;
        }
        if (remaining > size - i) return false;
        for (unsigned j = 0; j < remaining; ++j) {
            const auto next = data[i++];
            if ((next & 0xc0) != 0x80) return false;
            value = (value << 6) | (next & 0x3f);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) {
            return false;
        }
    }
    return true;
}

BlePayloadError check_payload(BlePayloadKind kind, const std::uint8_t* data,
                              std::size_t size, BleValidationOptions options) noexcept
{
    const PayloadShape* shape = nullptr;
    for (const auto& entry : shapes) {
        if (entry.kind == kind) {
            shape = &entry;
            break;
        }
    }
    if (shape == nullptr) return BlePayloadError::UnsupportedKind;
    auto max_size = shape->max_size;
    if (kind == BlePayloadKind::Fuel) max_size = options.fuel_max_bytes;
    if (kind == BlePayloadKind::Battery) max_size = options.battery_max_bytes;
    if (max_size < shape->min_size) return BlePayloadError::InvalidConfiguration;
    if (size < shape->min_size || size > max_size || (data == nullptr && size != 0)) {
        return BlePayloadError::InvalidLength;
    }

    switch (kind) {
        case BlePayloadKind::Navigation:
            return data[0] <= 5 || data[0] == 255 ? BlePayloadError::None : BlePayloadError::InvalidEnum;
        case BlePayloadKind::Street:
            return valid_street(data, size, options.reject_ascii_controls)
                ? BlePayloadError::None : BlePayloadError::InvalidText;
        case BlePayloadKind::VibrationStrength:
            return data[0] <= 100 ? BlePayloadError::None : BlePayloadError::OutOfRange;
        case BlePayloadKind::TestBuzz:
            return data[0] >= 1 && data[0] <= 3 ? BlePayloadError::None : BlePayloadError::InvalidEnum;
        case BlePayloadKind::Trip:
            return read_u32_le(data + 2) <= static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())
                ? BlePayloadError::None : BlePayloadError::OutOfRange;
        case BlePayloadKind::Fuel:
            return data[0] <= 100 || data[0] == 255 ? BlePayloadError::None : BlePayloadError::OutOfRange;
        case BlePayloadKind::Battery:
            return BlePayloadError::None;
        case BlePayloadKind::Unsupported:
            return BlePayloadError::UnsupportedKind;
    }
    return BlePayloadError::UnsupportedKind;
}

} // namespace

BlePayloadError validate_ble_payload(BlePayloadKind kind, const std::uint8_t* data, std::size_t size,
                                     BleValidationOptions options, RejectionCounters* counters) noexcept
{
    const auto error = check_payload(kind, data, size, options);
    if (counters != nullptr) counters->record(error);
    return error;
}

} // namespace motosync
