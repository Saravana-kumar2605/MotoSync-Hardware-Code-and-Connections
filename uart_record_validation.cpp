#include "uart_record_validation.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <string_view>

namespace motosync {
namespace {

bool valid_range(const std::optional<NumericRange>& range) noexcept
{
    return !range || (std::isfinite(range->minimum) && std::isfinite(range->maximum) &&
                      range->minimum <= range->maximum);
}

bool within(double value, const std::optional<NumericRange>& range) noexcept
{
    return !range || (range->minimum <= value && value <= range->maximum);
}

ValidationError parse_decimal(std::string_view token, double& value) noexcept
{
    if (token.empty()) return ValidationError::InvalidNumber;
    std::size_t pos = 0;
    const auto sign = [&] {
        if (pos < token.size() && (token[pos] == '+' || token[pos] == '-')) ++pos;
    };
    const auto digits = [&] {
        const auto start = pos;
        while (pos < token.size() && token[pos] >= '0' && token[pos] <= '9') ++pos;
        return pos - start;
    };
    sign();
    auto count = digits();
    if (pos < token.size() && token[pos] == '.') {
        ++pos;
        count += digits();
    }
    if (count == 0) return ValidationError::InvalidNumber;
    if (pos < token.size() && (token[pos] == 'e' || token[pos] == 'E')) {
        ++pos;
        sign();
        if (digits() == 0) return ValidationError::InvalidNumber;
    }
    if (pos != token.size()) return ValidationError::InvalidNumber;

    // Arduino's C locale uses a decimal point. A different locale cannot
    // silently change the grammar or accept a partially converted token.
    char terminated[UartValidationConfig::buffer_capacity + 1];
    token.copy(terminated, token.size());
    terminated[token.size()] = '\0';
    char* end = nullptr;
    const auto previous_errno = errno;
    errno = 0;
    value = std::strtod(terminated, &end);
    const bool range_error = errno == ERANGE;
    errno = previous_errno;
    if (end != terminated + token.size()) return ValidationError::InvalidNumber;
    return range_error || !std::isfinite(value) ? ValidationError::OutOfRange : ValidationError::None;
}

ValidationError parse_adc(std::string_view token, std::uint32_t& value, std::uint32_t maximum) noexcept
{
    if (token.empty()) return ValidationError::InvalidNumber;
    value = 0;
    bool overflow = false;
    for (const char digit : token) {
        if (digit < '0' || digit > '9') return ValidationError::InvalidNumber;
        const auto next = static_cast<std::uint32_t>(digit - '0');
        if (next > maximum || value > (maximum - next) / 10) overflow = true;
        if (!overflow) value = value * 10 + next;
    }
    return overflow ? ValidationError::OutOfRange : ValidationError::None;
}

bool parse_flag(std::string_view token, bool& value) noexcept
{
    if (token == "0" || token == "1") {
        value = token == "1";
        return true;
    }
    return false;
}

ValidationError parse_record(std::string_view line, const UartValidationConfig& config,
                             UartVehicleRecord& value) noexcept
{
    const auto prefix_end = line.find(',');
    if (line.substr(0, prefix_end) != "DATA") return ValidationError::InvalidPrefix;
    if (prefix_end == std::string_view::npos) return ValidationError::InvalidFieldCount;
    line.remove_prefix(prefix_end + 1);

    std::array<std::string_view, 17> fields;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const auto comma = line.find(',');
        const bool last = i == fields.size() - 1;
        if (last != (comma == std::string_view::npos)) return ValidationError::InvalidFieldCount;
        fields[i] = line.substr(0, comma);
        if (!last) line.remove_prefix(comma + 1);
    }

    double* const measurements[] = {
        &value.ax, &value.ay, &value.az, &value.gx, &value.gy, &value.gz,
        &value.temperature, &value.lux, &value.latitude, &value.longitude, &value.speed,
    };
    for (std::size_t i = 0; i < std::size(measurements); ++i) {
        auto& measurement = *measurements[i];
        const auto error = parse_decimal(fields[i], measurement);
        if (error != ValidationError::None) return error;
        if (config.require_float_measurements && i != 8 && i != 9) {
            const auto magnitude = std::abs(measurement);
            if (magnitude > std::numeric_limits<float>::max() ||
                (magnitude != 0 && magnitude < std::numeric_limits<float>::denorm_min())) {
                return ValidationError::OutOfRange;
            }
        }
    }
    if (!within(value.ax, config.acceleration) || !within(value.ay, config.acceleration) ||
        !within(value.az, config.acceleration) || !within(value.gx, config.gyroscope) ||
        !within(value.gy, config.gyroscope) || !within(value.gz, config.gyroscope) ||
        !within(value.temperature, config.temperature) || !within(value.lux, config.lux) ||
        !within(value.speed, config.speed) || value.latitude < -90 || value.latitude > 90 ||
        value.longitude < -180 || value.longitude > 180) {
        return ValidationError::OutOfRange;
    }
    if (!parse_flag(fields[11], value.gps_fix) || !parse_flag(fields[12], value.sound) ||
        !parse_flag(fields[15], value.mpu_ok) || !parse_flag(fields[16], value.light_ok)) {
        return ValidationError::InvalidEnum;
    }
    const auto adc_error = parse_adc(fields[13], value.fuel_raw, config.fuel_adc_max);
    if (adc_error != ValidationError::None) return adc_error;
    if (config.require_integer_percent) {
        std::uint32_t percent{};
        const auto error = parse_adc(fields[14], percent, 100);
        value.fuel_percent = percent;
        return error;
    }
    const auto percent_error = parse_decimal(fields[14], value.fuel_percent);
    if (percent_error != ValidationError::None) return percent_error;
    return value.fuel_percent >= 0 && value.fuel_percent <= 100
        ? ValidationError::None : ValidationError::OutOfRange;
}

ValidationError parse_app(std::string_view line, UartAppRecord& value) noexcept
{
    std::array<std::string_view, 7> fields;
    for (auto& field : fields) {
        const auto comma = line.find(',');
        if (comma == std::string_view::npos) return ValidationError::InvalidFieldCount;
        field = line.substr(0, comma);
        line.remove_prefix(comma + 1);
    }
    if (!parse_flag(fields[0], value.ble_connected)) return ValidationError::InvalidEnum;
    constexpr std::uint32_t maxima[] = {255, 65535, 65535, 99999999, 100, 300};
    std::uint32_t parsed[std::size(maxima)]{};
    for (std::size_t i = 0; i < std::size(maxima); ++i) {
        const auto error = parse_adc(fields[i + 1], parsed[i], maxima[i]);
        if (error != ValidationError::None) return error;
    }
    if (parsed[0] > 5 && parsed[0] != 255) return ValidationError::InvalidEnum;
    if (line.size() >= value.street.size()) return ValidationError::InvalidLength;
    for (const unsigned char c : line) {
        if (c < 0x20 || c > 0x7e) return ValidationError::InvalidText;
    }
    line.copy(value.street.data(), line.size());
    value.direction = static_cast<std::uint8_t>(parsed[0]);
    value.distance = static_cast<std::uint16_t>(parsed[1]);
    value.eta = static_cast<std::uint16_t>(parsed[2]);
    value.remaining = parsed[3];
    value.buzz = static_cast<std::uint8_t>(parsed[4]);
    value.range = static_cast<std::uint16_t>(parsed[5]);
    return ValidationError::None;
}

} // namespace

UartValidationConfig UartValidationConfig::esp32_bridge() noexcept
{
    UartValidationConfig config{'\n', 4095};
    config.max_record_bytes = 220;
    config.max_app_body_bytes = 119;
    config.allow_cr_before_lf = true;
    config.require_integer_percent = true;
    config.require_float_measurements = true;
    config.lux = NumericRange{0, std::numeric_limits<float>::max()};
    config.speed = config.lux;
    return config;
}

UartRecordValidator::UartRecordValidator(UartValidationConfig config) noexcept
    : config_(config),
      configured_(config.delimiter != '\0' &&
                  std::string_view("DATA,0123456789.+-eE").find(config.delimiter) == std::string_view::npos &&
                  (!config.allow_cr_before_lf || config.delimiter == '\n') &&
                  (config.max_app_body_bytes == 0 ||
                   (config.delimiter == '\n' && config.max_app_body_bytes <= config.max_record_bytes)) &&
                  config.max_record_bytes > 0 && config.max_record_bytes <= config.buffer_capacity &&
                  valid_range(config.acceleration) && valid_range(config.gyroscope) &&
                  valid_range(config.temperature) && valid_range(config.lux) && valid_range(config.speed))
{
}

UartValidationResult UartRecordValidator::reject(ValidationError error) noexcept
{
    counters_.record(error);
    return {error, std::nullopt, std::nullopt};
}

UartValidationResult UartRecordValidator::push(char byte) noexcept
{
    if (!configured_) return reject(ValidationError::InvalidConfiguration);
    if (discarding_) {
        if (byte == config_.delimiter) discarding_ = false;
        return {};
    }
    if (byte != config_.delimiter) {
        const bool app_at_capacity = config_.max_app_body_bytes != 0 &&
            size_ >= config_.max_app_body_bytes + (config_.allow_cr_before_lf ? 1 : 0) &&
            size_ >= 4 && std::string_view(buffer_.data(), 4) == "APP,";
        if (size_ == config_.max_record_bytes || app_at_capacity) {
            size_ = 0;
            discarding_ = true;
            return reject(ValidationError::OversizedRecord);
        }
        buffer_[size_++] = byte;
        return {};
    }

    std::string_view line(buffer_.data(), size_);
    size_ = 0;
    if (config_.allow_cr_before_lf && !line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
    }
    if (config_.max_app_body_bytes != 0 && line.substr(0, line.find(',')) == "APP") {
        if (line.size() > config_.max_app_body_bytes) return reject(ValidationError::OversizedRecord);
        if (line.size() == 3) return reject(ValidationError::InvalidFieldCount);
        UartAppRecord app{};
        const auto error = parse_app(line.substr(4), app);
        if (error != ValidationError::None) return reject(error);
        return {ValidationError::None, std::nullopt, app};
    }
    if (config_.max_app_body_bytes != 0 && line.size() >= config_.max_record_bytes) {
        return reject(ValidationError::OversizedRecord);
    }
    UartVehicleRecord record{};
    const auto error = parse_record(line, config_, record);
    if (error != ValidationError::None) return reject(error);
    return {ValidationError::None, record, std::nullopt};
}

UartValidationResult UartRecordValidator::finish() noexcept
{
    if (!configured_) return reject(ValidationError::InvalidConfiguration);
    const bool incomplete = size_ != 0;
    size_ = 0;
    discarding_ = false;
    return incomplete ? reject(ValidationError::IncompleteRecord) : UartValidationResult{};
}

} // namespace motosync
