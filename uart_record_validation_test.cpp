#include "core/cluster_security/uart_record_validation.h"

#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>

namespace {

using namespace motosync;
using Error = ValidationError;

constexpr std::uint32_t fixture_adc_max = 4095;
constexpr std::array<std::string_view, 18> fields{
    "DATA", "+1.25", "-2", "3", "4", "5", "6", "2.5e1", "80", "-90", "180", "0",
    "1", "0", "4095", "100", "1", "0",
};

unsigned named_cases = 0;
bool passed = true;

void expect(bool condition, const char* description)
{
    ++named_cases;
    if (!condition) {
        std::cerr << "UART check failed: " << description << '\n';
        passed = false;
    }
}

std::string make_record(std::size_t index = fields.size(), std::string_view replacement = {})
{
    std::string line;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (i != 0) line += ',';
        line += i == index ? replacement : fields[i];
    }
    return line;
}

struct Receiver {
    explicit Receiver(UartValidationConfig config) : parser(config) {}

    void feed(std::string_view bytes)
    {
        for (const auto byte : bytes) observe(parser.push(byte));
    }

    void observe(const UartValidationResult& result)
    {
        if (result.error != Error::None) {
            error = result.error;
            ++rejected;
            if (result.record) passed = false;
        } else if (result.record) {
            accepted = result.record;
            ++published;
        }
    }

    UartRecordValidator parser;
    unsigned published = 0;
    unsigned rejected = 0;
    Error error = Error::None;
    std::optional<UartVehicleRecord> accepted;
};

void expect_rejection(Receiver& receiver, std::string_view line, Error error, const char* description)
{
    const auto before = receiver.published;
    const auto rejected = receiver.rejected;
    const auto count = receiver.parser.counters().count(error);
    receiver.feed(line);
    receiver.feed("\n");
    expect(receiver.error == error && receiver.published == before &&
           receiver.rejected == rejected + 1 &&
           receiver.parser.counters().count(error) == count + 1, description);
}

void check_records()
{
    UartValidationConfig config{'\n', fixture_adc_max};
    config.max_record_bytes = 100;
    Receiver receiver(config);
    const auto valid = make_record();
    expect(receiver.parser.configured(), "valid configuration");
    receiver.feed(valid.substr(0, 7));
    expect(receiver.published == 0 && receiver.rejected == 0, "partial chunk remains pending");
    receiver.feed(valid.substr(7));
    expect(receiver.published == 0 && receiver.rejected == 0, "delimiter required");
    receiver.feed("\n");
    const auto& sample = receiver.accepted;
    expect(receiver.published == 1 && sample && sample->ax == 1.25 && sample->ay == -2 &&
           sample->az == 3 && sample->gx == 4 && sample->gy == 5 && sample->gz == 6 &&
           sample->temperature == 25 && sample->lux == 80 && sample->latitude == -90 &&
           sample->longitude == 180 && sample->speed == 0 && sample->gps_fix && !sample->sound &&
           sample->fuel_raw == fixture_adc_max && sample->fuel_percent == 100 && sample->mpu_ok &&
           !sample->light_ok, "publish all seventeen fields together");

    expect_rejection(receiver, "", Error::InvalidPrefix, "empty record");
    expect_rejection(receiver, make_record(0, "DATAx"), Error::InvalidPrefix, "wrong prefix");
    expect_rejection(receiver, "DATA", Error::InvalidFieldCount, "prefix alone");
    expect_rejection(receiver, valid.substr(0, valid.size() - 2), Error::InvalidFieldCount, "missing field");
    expect_rejection(receiver, valid + ",0", Error::InvalidFieldCount, "additional field");
    expect_rejection(receiver, valid + ",", Error::InvalidFieldCount, "trailing comma");
    expect_rejection(receiver, make_record(1, ""), Error::InvalidNumber, "empty numeric field");
    expect_rejection(receiver, make_record(1, "1x"), Error::InvalidNumber, "trailing numeric junk");
    expect_rejection(receiver, make_record(1, " 1"), Error::InvalidNumber, "whitespace");
    expect_rejection(receiver, make_record(1, "+-1"), Error::InvalidNumber, "double sign");
    expect_rejection(receiver, make_record(1, "0x1p0"), Error::InvalidNumber, "hexadecimal float");
    expect_rejection(receiver, make_record(1, std::string("1\0", 2)), Error::InvalidNumber, "embedded NUL");
    expect_rejection(receiver, make_record(2, "NaN"), Error::InvalidNumber, "NaN");
    expect_rejection(receiver, make_record(3, "+inf"), Error::InvalidNumber, "positive infinity");
    expect_rejection(receiver, make_record(4, "-Infinity"), Error::InvalidNumber, "negative infinity");
    expect_rejection(receiver, make_record(5, "1e9999"), Error::OutOfRange, "overflowing exponent");
    expect_rejection(receiver, make_record(9, "-90.01"), Error::OutOfRange, "southern latitude bound");
    expect_rejection(receiver, make_record(9, "90.01"), Error::OutOfRange, "northern latitude bound");
    expect_rejection(receiver, make_record(10, "181"), Error::OutOfRange, "eastern longitude bound");
    expect_rejection(receiver, make_record(10, "-181"), Error::OutOfRange, "western longitude bound");
    expect_rejection(receiver, make_record(12, "2"), Error::InvalidEnum, "GPS fix flag");
    expect_rejection(receiver, make_record(13, "true"), Error::InvalidEnum, "sound flag");
    expect_rejection(receiver, make_record(16, "-1"), Error::InvalidEnum, "MPU flag");
    expect_rejection(receiver, make_record(17, "01"), Error::InvalidEnum, "light flag");
    expect_rejection(receiver, make_record(14, "4096"), Error::OutOfRange, "ADC configured maximum");
    expect_rejection(receiver, make_record(14, "4294967296"), Error::OutOfRange, "ADC integer overflow");
    expect_rejection(receiver, make_record(14, "-1"), Error::InvalidNumber, "negative ADC");
    expect_rejection(receiver, make_record(14, "1.0"), Error::InvalidNumber, "fractional ADC");
    expect_rejection(receiver, make_record(15, "-0.1"), Error::OutOfRange, "negative percentage");
    expect_rejection(receiver, make_record(15, "100.1"), Error::OutOfRange, "percentage exceeds 100");
    expect_rejection(receiver, make_record(15, "nan"), Error::InvalidNumber, "non-finite percentage");
    expect_rejection(receiver, valid + "\r", Error::InvalidEnum, "CRLF disabled by default");
    expect(receiver.published == 1 && sample && sample->fuel_raw == fixture_adc_max &&
           sample->latitude == -90, "rejections preserve previously published record");

    receiver.feed(valid);
    receiver.observe(receiver.parser.finish());
    receiver.observe(receiver.parser.finish());
    expect(receiver.error == Error::IncompleteRecord && receiver.published == 1 &&
           receiver.parser.counters().count(Error::IncompleteRecord) == 1, "genuine boundary rejects pending frame once");
    receiver.feed(make_record(9, "90") + '\n');
    receiver.feed(make_record(10, "-180") + '\n');
    receiver.feed(make_record(14, "0") + '\n');
    receiver.feed(make_record(15, "0") + '\n');
    receiver.feed(make_record(15, "0.25") + '\n');
    expect(receiver.published == 6 && sample && sample->fuel_percent == 0.25,
           "accept inclusive geographic and fuel limits and fractional percentage");

    const std::string long_record(100, 'X');
    expect_rejection(receiver, long_record, Error::InvalidPrefix, "exact configured buffer size");
    expect_rejection(receiver, long_record + valid, Error::OversizedRecord, "discard suffix of oversized frame");
    receiver.feed(long_record + valid);
    receiver.observe(receiver.parser.finish());
    expect(receiver.parser.counters().count(Error::OversizedRecord) == 2 &&
           receiver.parser.counters().count(Error::IncompleteRecord) == 1, "overflow counted once at end of stream");
    receiver.feed(valid + '\n');
    expect(receiver.published == 7, "recover after discarded frame");
}

void check_configuration()
{
    UartValidationConfig crlf{'\n', fixture_adc_max};
    crlf.allow_cr_before_lf = true;
    Receiver receiver(crlf);
    receiver.feed(make_record() + "\r\n");
    expect(receiver.published == 1, "configured CRLF");
    Receiver alternative(UartValidationConfig{';', fixture_adc_max});
    alternative.feed(make_record() + ';');
    expect(alternative.published == 1, "alternate frame delimiter");
    Receiver at_capacity(UartValidationConfig{'\n', fixture_adc_max});
    const auto padding = UartValidationConfig::buffer_capacity - make_record().size();
    const auto full_frame = make_record(14, std::string(padding, '0') + "4095");
    at_capacity.feed(full_frame + '\n');
    expect(at_capacity.published == 1 && at_capacity.accepted &&
           at_capacity.accepted->fuel_raw == fixture_adc_max, "accept a valid frame at the built-in capacity");
    expect_rejection(at_capacity, full_frame + "0", Error::OversizedRecord, "reject above the built-in capacity");
    crlf.acceleration = NumericRange{-2, 3};
    crlf.gyroscope = NumericRange{4, 6};
    crlf.temperature = NumericRange{25, 25};
    crlf.lux = NumericRange{0, 80};
    crlf.speed = NumericRange{0, 1};
    Receiver bounded(crlf);
    bounded.feed(make_record() + '\n');
    expect(bounded.published == 1, "configured measurement bounds are inclusive");
    expect_rejection(bounded, make_record(1, "3.1"), Error::OutOfRange, "acceleration range");
    expect_rejection(bounded, make_record(4, "3"), Error::OutOfRange, "gyroscope range");
    expect_rejection(bounded, make_record(7, "24.9"), Error::OutOfRange, "temperature range");
    expect_rejection(bounded, make_record(8, "-1"), Error::OutOfRange, "lux range");
    expect_rejection(bounded, make_record(11, "2"), Error::OutOfRange, "speed range");
    expect(!UartRecordValidator(UartValidationConfig{',', fixture_adc_max}).configured(), "invalid delimiter");
    auto invalid = crlf;
    invalid.max_record_bytes = invalid.buffer_capacity + 1;
    Receiver oversized(invalid);
    oversized.feed("D");
    expect(!oversized.parser.configured() && oversized.error == Error::InvalidConfiguration &&
           oversized.parser.counters().count(Error::InvalidConfiguration) == 0, "invalid cap excluded from input counters");
    invalid = crlf;
    invalid.lux = NumericRange{1, 0};
    expect(!UartRecordValidator(invalid).configured(), "reversed range");
    invalid.lux = NumericRange{0, std::numeric_limits<double>::infinity()};
    expect(!UartRecordValidator(invalid).configured(), "non-finite range");
}

void check_generated()
{
    UartValidationConfig config{'\n', fixture_adc_max};
    config.max_record_bytes = 100;
    Receiver receiver(config);
    const auto valid = make_record() + '\n';
    std::uint32_t seed = 7;
    for (unsigned i = 0; i < 512; ++i) {
        seed = seed * 1664525u + 1013904223u;
        const unsigned category = i % 4;
        switch (category) {
            case 0: receiver.feed(make_record(1 + seed % 11, "#")); break;
            case 1: receiver.feed(make_record() + ",0"); break;
            case 2: receiver.feed(std::string(101 + seed % 140, 'A')); break;
            case 3: receiver.feed(make_record(0, "BAD")); break;
        }
        receiver.feed("\n");
        if (!passed || receiver.published != i || receiver.rejected != i + 1) {
            expect(false, "generated rejection leaves accepted state unchanged");
            return;
        }
        receiver.feed(valid);
        if (receiver.published != i + 1) {
            expect(false, "generated rejection recovers at next valid record");
            return;
        }
    }
    expect(receiver.parser.counters().count(Error::InvalidPrefix) == 128 &&
           receiver.parser.counters().count(Error::InvalidFieldCount) == 128 &&
           receiver.parser.counters().count(Error::InvalidNumber) == 128 &&
           receiver.parser.counters().count(Error::OversizedRecord) == 128,
           "generated cases count one redacted reason each");
    std::cout << "UART generated cases: 512 rejections and 512 recovery records\n";

    for (unsigned i = 0; i <= RejectionCounters::maximum; ++i) receiver.feed("\n");
    expect(receiver.parser.counters().count(Error::InvalidPrefix) == RejectionCounters::maximum &&
           receiver.parser.counters().count(Error::InvalidNumber) == 128 &&
           receiver.published == 512, "UART counters saturate independently of accepted state");
}

} // namespace

int main()
{
    check_records();
    check_configuration();
    check_generated();
    std::cout << "UART named checks: " << named_cases << '\n';
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
