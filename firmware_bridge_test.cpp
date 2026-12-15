#include "core/cluster_security/firmware_bridge.h"

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

using namespace motosync;
constexpr auto data_prefix = "DATA,";
constexpr auto data_tail = ",0,0,0,0,0,0,0,-90,180,0,1,0,4095,";
constexpr auto app_prefix = "APP,1,1,200,65535,99999999,100,300,";

unsigned checks = 0;
bool passed = true;

void expect(bool condition, const char* label)
{
    ++checks;
    if (!condition) {
        std::cerr << label << '\n';
        passed = false;
    }
}

std::string data(const char* ax = "0", const char* percent = "100")
{
    return std::string(data_prefix) + ax + data_tail + percent + ",1,1";
}

UartValidationResult feed(UartRecordValidator& validator, std::string_view bytes)
{
    UartValidationResult result;
    for (const auto byte : bytes) {
        const auto event = validator.push(byte);
        if (event.record || event.app || event.error != ValidationError::None) result = event;
    }
    return result;
}

void check_uart()
{
    UartRecordValidator uart(UartValidationConfig::esp32_bridge());
    UartBridgeFreshness bridge(bridge_data_ms, bridge_app_ms);
    expect(!bridge.app().is_valid() && !bridge.vehicle().is_valid(), "default unavailable");
    const auto pending = feed(uart, data());
    expect(!pending.record && !pending.app, "no partial publication");
    const auto valid_data = feed(uart, "\r\n");
    expect(valid_data.record && !valid_data.app && valid_data.record->fuel_raw == 4095, "DATA CRLF and ADC");
    bridge.receive(valid_data, 0);
    const auto street = feed(uart, std::string(app_prefix) + "Main, West\n");
    expect(street.app && !street.record && std::string_view(street.app->street.data()) == "Main, West",
           "APP LF and comma tail");
    bridge.receive(street, 1000);
    expect(bridge.vehicle().timestamp_ms == 0 && bridge.app().timestamp_ms == 1000, "independent timestamps");
    const auto empty = feed(uart, std::string(app_prefix) + "\r\n");
    expect(empty.app && empty.app->street[0] == '\0', "empty APP street");
    bridge.receive(empty, 1999);
    bridge.poll(2000);
    expect(bridge.vehicle().status == SignalStatus::Stale && bridge.app().is_valid(), "APP does not refresh DATA");
    bridge.receive(valid_data, 4000);
    bridge.poll(4999);
    expect(bridge.vehicle().is_valid() && bridge.app().status == SignalStatus::Stale, "DATA does not refresh APP");
    const auto rejected = feed(uart, data("0", "10.5") + "\n");
    bridge.receive(rejected, 5050);
    expect(rejected.error == ValidationError::InvalidNumber && bridge.vehicle().timestamp_ms == 4000,
           "reject fractional fuel without publishing");
    expect(feed(uart, data("0", "101") + "\n").error == ValidationError::OutOfRange, "percentage limit");
    expect(feed(uart, data("3.40282346e38") + "\n").record.has_value(), "finite narrowing near max");
    expect(feed(uart, data("3.40282347e38") + "\n").error == ValidationError::OutOfRange, "float overflow");
    expect(feed(uart, data("1e-46") + "\n").error == ValidationError::OutOfRange, "float underflow");
    expect(feed(uart, data("1.40129847e-45") + "\n").record.has_value(), "float denormal boundary");
    expect(feed(uart, std::string(app_prefix) + "x\ry\n").error == ValidationError::InvalidText, "embedded CR");
    expect(feed(uart, "APP,1,6,0,0,0,0,0,\n").error == ValidationError::InvalidEnum, "APP enum");
    expect(feed(uart, "APP,1,0,0,0,0,0,301,\n").error == ValidationError::OutOfRange, "APP range");
    expect(feed(uart, "APP,1,0,0,0,0,0,0\n").error == ValidationError::InvalidFieldCount, "missing street delimiter");
    // Pad a numeric field whose syntax permits leading zeros.
    const std::string app_minimum = "APP,1,0,0,0,0,0,0,";
    auto padded_app = app_minimum;
    padded_app.insert(6, 119 - app_minimum.size(), '0');
    expect(padded_app.size() == 119 && feed(uart, padded_app + "\r\n").app, "119 byte APP body");
    expect(feed(uart, padded_app + "x\n").error == ValidationError::OversizedRecord, "120 byte APP body");
    const auto exact_data = data((std::string(219 - data().size(), '0') + "0").c_str());
    expect(exact_data.size() == 219 && feed(uart, exact_data + "\r\n").record, "219 byte DATA body");
    expect(feed(uart, exact_data + "x\n").error == ValidationError::OversizedRecord, "220 byte DATA body");
    expect(feed(uart, std::string(221, 'X') + data() + '\n').error == ValidationError::OversizedRecord &&
           feed(uart, data() + '\n').record, "discard entire oversized frame and recover");
    bridge.poll(3999);
    expect(!bridge.vehicle().is_valid() && !bridge.app().is_valid(), "clock regression invalidates UART");
}

void check_navigation()
{
    FirmwareNavigationBridge phone(bridge_ble_deadlines);
    const auto id = phone.connect();
    if (!id) { expect(false, "BLE connect"); return; }
    const std::uint8_t nav[] = {1, 200, 0};
    const std::uint8_t stop[] = {255, 0, 0};
    const std::uint8_t strength[] = {75};
    const std::uint8_t test_buzz[] = {2};
    const std::uint8_t trip[] = {3, 0, 10, 0, 0, 0};
    const std::uint8_t road[] = {'A', ',', ' ', 0xc3, 0xa9};
    const auto receive = [&](auto kind, const auto& bytes, MonotonicMilliseconds now) {
        return phone.receive(*id, kind, bytes, sizeof(bytes), now).outcome;
    };
    expect(phone.snapshot().direction == 255, "no initial guidance");
    expect(receive(BlePayloadKind::Navigation, nav, 0) == FreshnessOutcome::Applied &&
           receive(BlePayloadKind::Street, road, 0) == FreshnessOutcome::Applied &&
           receive(BlePayloadKind::Trip, trip, 0) == FreshnessOutcome::Applied &&
           receive(BlePayloadKind::VibrationStrength, strength, 0) == FreshnessOutcome::Applied &&
           phone.snapshot().eta == 3 && std::string_view(phone.snapshot().street.data()) == "A, ?",
           "navigation and sanitized street");
    expect(receive(BlePayloadKind::TestBuzz, test_buzz, 2998) == FreshnessOutcome::Applied,
           "test pulse queued");
    expect(receive(BlePayloadKind::Navigation, test_buzz, 2999) == FreshnessOutcome::RejectedPayload &&
           phone.counters().count(ValidationError::InvalidLength) == 1, "malformed NAV at boundary");
    phone.poll(2999);
    expect(phone.snapshot().direction == 1, "valid before expiry");
    phone.poll(3000);
    const auto expired = phone.snapshot();
    const auto work = phone.take_haptic_work();
    expect(expired.ble_connected && expired.direction == 255 && expired.eta == 0 && expired.street[0] == '\0',
           "APP heartbeat hides expired guidance independently of BLE");
    expect(work.cancel && work.pulse == 0 && work.strength == 75, "cancel pending and active pulse, retain strength");
    UartRecordValidator uart(UartValidationConfig::esp32_bridge());
    UartBridgeFreshness receiver(bridge_data_ms, bridge_app_ms);
    bool off_heartbeats = true;
    for (MonotonicMilliseconds now = 3500; now <= 5000; now += 500) {
        phone.poll(now);
        const auto app = phone.snapshot();
        char line[120]{};
        std::snprintf(line, sizeof(line), "APP,%u,%u,%u,%u,%lu,%u,300,%s\n",
                      static_cast<unsigned>(app.ble_connected), static_cast<unsigned>(app.direction),
                      static_cast<unsigned>(app.distance), static_cast<unsigned>(app.eta),
                      static_cast<unsigned long>(app.remaining), static_cast<unsigned>(app.buzz),
                      app.street.data());
        receiver.receive(feed(uart, line), now);
        off_heartbeats = off_heartbeats && receiver.app().is_valid() &&
            receiver.app().value.direction == 255 && receiver.app().value.street[0] == '\0';
    }
    expect(off_heartbeats && receiver.app().timestamp_ms == 5000 && !receiver.vehicle().is_valid(),
           "fresh APP heartbeats keep expired navigation hidden end to end");
    phone.poll(5001);
    expect(!phone.take_haptic_work().cancel && phone.snapshot().direction == 255,
           "repeated heartbeats stay off and cancellation is idempotent");
    expect(receive(BlePayloadKind::Navigation, nav, 5100) == FreshnessOutcome::Applied &&
           std::string_view(phone.snapshot().street.data()) == "A, ?" && phone.snapshot().eta == 0,
           "same-road recovery without stale trip");
    expect(phone.receive(*id, BlePayloadKind::Street, nullptr, 0, 5101).outcome == FreshnessOutcome::Applied &&
           phone.snapshot().street[0] == '\0', "zero-length street clears value");
    expect(receive(BlePayloadKind::Street, road, 5102) == FreshnessOutcome::Applied &&
           receive(BlePayloadKind::TestBuzz, test_buzz, 5103) == FreshnessOutcome::Applied &&
           phone.take_haptic_work().pulse == 2, "simulate active pulse");
    expect(receive(BlePayloadKind::Navigation, stop, 5110) == FreshnessOutcome::Applied &&
           phone.take_haptic_work().cancel && !phone.take_haptic_work().cancel &&
           phone.snapshot().direction == 255, "stop cancels active pulse once");
    expect(receive(BlePayloadKind::Navigation, nav, 5120) == FreshnessOutcome::Applied &&
           phone.snapshot().street[0] == '\0', "stop clears street cache");
    phone.disconnect(*id);
    const auto next = phone.connect();
    expect(next && *next != *id && phone.snapshot().direction == 255 && phone.take_haptic_work().cancel &&
           !phone.take_haptic_work().cancel, "disconnect cancels and reconnect requires new input");
    expect(receive(BlePayloadKind::Navigation, nav, 5130) == FreshnessOutcome::WrongConnection &&
           phone.snapshot().direction == 255 && phone.snapshot().buzz == 75, "retired callback denied");
}

} // namespace

int main()
{
    check_uart();
    check_navigation();
    std::cout << "Pinned firmware bridge checks: " << checks << '\n';
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
