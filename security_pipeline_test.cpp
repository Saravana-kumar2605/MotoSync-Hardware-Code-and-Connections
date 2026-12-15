#include "core/cluster_security/ble_device_access.h"
#include "core/cluster_security/communication_freshness.h"

#include <cstdlib>
#include <iostream>

namespace {

using namespace motosync;
constexpr BondIdentity owner{{1}};
constexpr BondIdentity stranger{{2}};
constexpr BleLinkEvidence enrolled_link{owner, true, true, true, true};
constexpr BleLinkEvidence unregistered_link{stranger, true, true, true, true};
constexpr BleLinkEvidence unverified_link{owner, true, false, false, true};

class Storage final : public BleDeviceStorage {
public:
    bool load(BleDeviceRegistry& out) noexcept override { out = saved_; return true; }
    bool replace(const BleDeviceRegistry& in) noexcept override { saved_ = in; return true; }

private:
    BleDeviceRegistry saved_{};
};

// Host stand-in for serialized GATT callbacks and existing application dispatch.
struct Receiver {
    Storage storage;
    BleDeviceAccess access{storage};
    BleFreshness freshness{{5, 6, 7}};
    unsigned dispatches = 0;
    unsigned cancellations = 0;
    bool remote_work_queued = false;

    void apply_cancellation(BleFreshnessResult result)
    {
        if (result.cancel_remote_haptics) {
            remote_work_queued = false;
            ++cancellations;
        }
    }

    template <std::size_t N>
    bool receive(const BleLinkEvidence& link, ConnectionId id, BlePayloadKind kind,
                 const std::uint8_t (&bytes)[N], MonotonicMilliseconds at)
    {
        if (access.authorize(link) != DeviceAccessResult::Applied) return false;
        const auto result = freshness.receive(id, kind, bytes, N, at);
        apply_cancellation(result);
        if (result.outcome != FreshnessOutcome::Applied) return false;
        ++dispatches;
        if ((kind == BlePayloadKind::Navigation && bytes[0] != 255) || kind == BlePayloadKind::TestBuzz) {
            remote_work_queued = true;
        }
        return true;
    }
};

} // namespace

int main()
{
    using Kind = BlePayloadKind;
    using Status = SignalStatus;
    using Access = DeviceAccessResult;
    Receiver app;
    unsigned checks = 0;
    bool passed = true;
    const auto expect = [&](bool condition, const char* description) {
        ++checks;
        if (!condition) {
            std::cerr << "Pipeline check failed: " << description << '\n';
            passed = false;
        }
    };
    const std::uint8_t turn[] = {1, 40, 0};
    const std::uint8_t malformed_turn[] = {6, 32, 0};
    const std::uint8_t valid_buzz[] = {1};
    const std::uint8_t malformed_buzz[] = {0};
    const std::uint8_t unrelated[] = {120, 0};
    expect(app.access.restore() == Access::Applied, "load a clean registry");
    expect(!app.receive(unregistered_link, 0, Kind::Navigation, turn, 0) &&
           app.freshness.navigation().status == Status::Unavailable && !app.remote_work_queued,
           "closed registry denies navigation and remote work");
    expect(app.access.enroll(enrolled_link, OwnerApproval::Granted) == Access::Applied, "owner enrollment");
    const auto connection = app.freshness.connect();
    if (!connection) return EXIT_FAILURE;
    expect(!app.receive(unverified_link, *connection, Kind::TestBuzz, valid_buzz, 0) &&
           app.dispatches == 0 && !app.remote_work_queued, "known bond without current security cannot buzz");
    expect(app.receive(enrolled_link, *connection, Kind::Navigation, turn, 0) &&
           app.remote_work_queued && app.freshness.navigation().timestamp_ms == 0, "valid navigation dispatches at zero");
    expect(!app.receive(unregistered_link, *connection, Kind::Navigation, turn, 4) &&
           !app.receive(unregistered_link, *connection, Kind::TestBuzz, valid_buzz, 4), "unknown peer cannot refresh or buzz");
    expect(!app.receive(enrolled_link, *connection, Kind::Navigation, malformed_turn, 4) &&
           !app.receive(enrolled_link, *connection, Kind::TestBuzz, malformed_buzz, 4) &&
           app.dispatches == 1 && app.freshness.navigation().timestamp_ms == 0 &&
           app.freshness.navigation().value.distance_m == 40, "malformed commands leave state and dispatch count intact");
    expect(app.receive(enrolled_link, *connection, Kind::Battery, unrelated, 4) &&
           app.freshness.navigation().timestamp_ms == 0, "unrelated accepted packet leaves navigation time intact");
    app.apply_cancellation(app.freshness.poll(4));
    expect(app.remote_work_queued && app.cancellations == 0, "just before expiry");
    app.apply_cancellation(app.freshness.poll(5));
    app.apply_cancellation(app.freshness.poll(6));
    expect(app.freshness.navigation().status == Status::Stale && !app.remote_work_queued &&
           app.cancellations == 1, "exact expiry clears queued work once");
    expect(app.receive(enrolled_link, *connection, Kind::Navigation, turn, 7) &&
           app.remote_work_queued, "fresh traffic restores dispatch");
    app.apply_cancellation(app.freshness.disconnect(*connection));
    app.apply_cancellation(app.freshness.disconnect(*connection));
    expect(app.freshness.navigation().status == Status::Unavailable && !app.remote_work_queued &&
           app.cancellations == 2, "disconnect clears state and cancels once");

    const auto reconnect = app.freshness.connect();
    if (!reconnect) return EXIT_FAILURE;
    expect(!app.receive(enrolled_link, *connection, Kind::TestBuzz, valid_buzz, 100) &&
           !app.remote_work_queued && app.freshness.navigation().status == Status::Unavailable,
           "retired callback cannot affect authenticated reconnect");
    expect(app.receive(enrolled_link, *reconnect, Kind::TestBuzz, valid_buzz, 8) &&
           app.remote_work_queued, "accepted test buzz queued before revocation");
    expect(app.access.remove(owner, OwnerApproval::Granted) == Access::Applied &&
           !app.receive(enrolled_link, *reconnect, Kind::TestBuzz, valid_buzz, 9), "revocation denies further writes immediately");
    app.apply_cancellation(app.freshness.disconnect(*reconnect));
    app.apply_cancellation(app.freshness.poll(10));
    expect(!app.remote_work_queued && app.freshness.navigation().status == Status::Unavailable &&
           app.cancellations == 3 && app.dispatches == 4, "adapter retirement after revocation cancels and clears once");
    std::cout << "Combined gate checks: " << checks << '\n';
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
