#include "core/cluster_security/ble_device_access.h"
#include "core/cluster_security/communication_freshness.h"

#include <cstdlib>
#include <iostream>

namespace {

using namespace motosync;
using Result = DeviceAccessResult;
constexpr auto granted = OwnerApproval::Granted;
constexpr auto denied = OwnerApproval::Denied;

constexpr BondIdentity phone_a{{1}};
constexpr BondIdentity phone_b{{2}};
constexpr BondIdentity phone_c{{3}};
constexpr BondIdentity replacement_bond{{4}};

BleLinkEvidence secure_link(BondIdentity peer)
{
    return {peer, true, true, true, true};
}

class MemoryStorage final : public BleDeviceStorage {
public:
    BleDeviceRegistry durable{};
    unsigned writes = 0;
    bool fail_read = false;
    bool fail_write = false;

    bool load(BleDeviceRegistry& output) noexcept override
    {
        output = durable;
        return !fail_read;
    }

    bool replace(const BleDeviceRegistry& replacement) noexcept override
    {
        ++writes;
        if (fail_write) return false;
        durable = replacement;
        return true;
    }
};

unsigned cases = 0;
bool passed = true;

void expect(bool condition, const char* label)
{
    ++cases;
    if (!condition) {
        passed = false;
        std::cerr << "BLE device access check failed: " << label << '\n';
    }
}

void enrollment_and_access()
{
    MemoryStorage storage;
    BleDeviceAccess access(storage);
    const auto first = secure_link(phone_a);
    const auto second = secure_link(phone_b);
    const auto third = secure_link(phone_c);
    expect(access.authorize(first) == Result::StorageUnavailable && !access.enrolled_devices(),
           "deny access before restoration");
    expect(access.enroll(first, granted) == Result::StorageUnavailable, "deny enrollment before restoration");
    expect(access.restore() == Result::Applied && access.enrolled_devices() &&
           !(*access.enrolled_devices())[0] && !(*access.enrolled_devices())[1], "restore a clean empty registry");
    expect(access.authorize(first) == Result::UnknownPeer, "secure link alone does not grant access");
    expect(access.enroll(first, denied) == Result::ApprovalRequired && storage.writes == 0,
           "owner approval required even for first enrollment");
    expect(access.enroll(first, granted) == Result::Applied && storage.writes == 1, "enroll the first phone");
    expect(access.authorize(first) == Result::Applied, "recognize first phone");
    expect(access.enroll(second, granted) == Result::Applied && storage.writes == 2, "enroll the second phone");
    expect(access.authorize(second) == Result::Applied, "recognize second phone");
    expect(access.enroll(third, granted) == Result::RegistryFull && storage.writes == 2, "reject a third phone");
    expect(access.authorize(third) == Result::UnknownPeer, "deny the third phone");
    expect(access.enroll(second, granted) == Result::AlreadyEnrolled && storage.writes == 2,
           "duplicate at capacity is a no-op");
    expect(access.enroll(first, denied) == Result::ApprovalRequired, "duplicate does not bypass owner approval");

    const BleLinkEvidence insufficient[]{
        {phone_a, true, false, true, true},
        {phone_a, true, true, false, true},
        {phone_a, false, true, true, true},
        {phone_a, true, true, true, false},
        {std::nullopt, true, true, true, true},
        {BondIdentity{}, true, true, true, true},
    };
    for (const auto& link : insufficient) {
        expect(access.authorize(link) == Result::UnverifiedLink, "incomplete current security evidence denies access");
        expect(access.enroll(link, granted) == Result::UnverifiedLink, "incomplete evidence denies enrollment");
    }
    expect(storage.writes == 2 && access.rejection_count(Result::UnverifiedLink) == 12 &&
           access.rejection_count(Result::AlreadyEnrolled) == 0 && access.rejection_count(Result::Applied) == 0,
           "security refusals counted without recording successful operations");
    expect(access.authorize(first) == Result::Applied, "allow enrolled phone after reconnect security completes");
    expect(access.authorize(secure_link(replacement_bond)) == Result::UnknownPeer,
           "a different bond incarnation needs explicit enrollment");
}

void removal_and_restart()
{
    MemoryStorage storage;
    {
        BleDeviceAccess before(storage);
        expect(before.restore() == Result::Applied, "initial durable state loaded");
        expect(before.enroll(secure_link(phone_a), granted) == Result::Applied &&
               before.enroll(secure_link(phone_b), granted) == Result::Applied, "two enrollments persisted");
    }
    BleDeviceAccess access(storage);
    expect(access.authorize(secure_link(phone_a)) == Result::StorageUnavailable, "restart starts closed");
    expect(access.restore() == Result::Applied && access.authorize(secure_link(phone_a)) == Result::Applied &&
           access.authorize(secure_link(phone_b)) == Result::Applied, "authorized identities restored after restart");
    expect(access.remove(phone_a, denied) == Result::ApprovalRequired &&
           access.reset(denied) == Result::ApprovalRequired && storage.writes == 2,
           "unapproved removal and reset leave registry unchanged");
    expect(access.remove(BondIdentity{}, granted) == Result::InvalidIdentity &&
           access.remove(phone_c, granted) == Result::UnknownPeer && storage.writes == 2,
           "bad removal target does not change registry");
    expect(access.remove(phone_a, granted) == Result::Applied &&
           access.authorize(secure_link(phone_a)) == Result::UnknownPeer, "remove and deny an existing secure link");
    expect(access.enroll(secure_link(phone_c), granted) == Result::Applied &&
           access.authorize(secure_link(phone_b)) == Result::Applied, "replacement fills freed slot");
    BleDeviceAccess restarted(storage);
    expect(restarted.restore() == Result::Applied && restarted.authorize(secure_link(phone_a)) == Result::UnknownPeer &&
           restarted.authorize(secure_link(phone_c)) == Result::Applied, "removed phone stays removed after restart");
    expect(restarted.reset(granted) == Result::Applied &&
           restarted.authorize(secure_link(phone_c)) == Result::UnknownPeer, "authorized reset immediately denies access");
    BleDeviceAccess reset_restart(storage);
    expect(reset_restart.restore() == Result::Applied && reset_restart.authorize(secure_link(phone_b)) == Result::UnknownPeer &&
           reset_restart.authorize(secure_link(phone_c)) == Result::UnknownPeer, "reset persists across restart");
}

void storage_failure_and_diagnostics()
{
    const auto phone = secure_link(phone_a);
    MemoryStorage storage;
    storage.durable = {phone_a, phone_a};
    BleDeviceAccess access(storage);
    expect(access.restore() == Result::InvalidRegistry && !access.enrolled_devices() &&
           access.authorize(phone) == Result::StorageUnavailable, "duplicate durable records fail closed");
    storage.durable = {BondIdentity{}, phone_a};
    expect(access.restore() == Result::InvalidRegistry, "invalid durable identity fails closed");
    storage.durable = {phone_a, std::nullopt};
    storage.fail_read = true;
    expect(access.restore() == Result::StorageFailure && access.authorize(phone) == Result::StorageUnavailable,
           "partial read result is discarded");
    storage.fail_read = false;
    expect(access.restore() == Result::Applied && access.authorize(phone) == Result::Applied, "read retry restores access");
    storage.fail_read = true;
    expect(access.restore() == Result::StorageFailure && !access.enrolled_devices(),
           "a failed reload invalidates an old in-memory registry");
    storage.fail_read = false;
    expect(access.restore() == Result::Applied, "load durable snapshot before write failure");

    storage.fail_write = true;
    expect(access.enroll(secure_link(phone_b), granted) == Result::StorageFailure &&
           !storage.durable[1] && access.authorize(phone) == Result::StorageUnavailable,
           "failed enrollment never opens access and locks the instance");
    expect(access.reset(denied) == Result::ApprovalRequired && access.restore() == Result::StorageUnavailable,
           "untrusted reset and reload do not clear the write-failure lock");
    expect(access.reset(granted) == Result::StorageFailure && !access.enrolled_devices(),
           "failed reset leaves the instance locked");
    storage.fail_write = false;
    expect(access.reset(granted) == Result::Applied && access.authorize(phone) == Result::UnknownPeer,
           "successful authorized reset reopens an empty registry");

    expect(access.enroll(phone, granted) == Result::Applied, "enroll for failed removal check");
    storage.fail_write = true;
    expect(access.remove(phone_a, granted) == Result::StorageFailure && storage.durable[0] &&
           access.authorize(phone) == Result::StorageUnavailable, "failed removal denies access in the live instance");
    expect(access.rejection_count(Result::StorageFailure) == 5 &&
           access.rejection_count(Result::InvalidRegistry) == 2, "counts differentiate failure reasons");
    for (unsigned i = 0; i <= BleDeviceAccess::max_diagnostic_count; ++i) {
        if (access.authorize(phone) != Result::StorageUnavailable) passed = false;
    }
    expect(access.rejection_count(Result::StorageUnavailable) == BleDeviceAccess::max_diagnostic_count &&
           access.rejection_count(Result::StorageFailure) == 5 &&
           access.rejection_count(static_cast<Result>(-1)) == 0, "diagnostic counts saturate independently");
    storage.fail_write = false;
    BleDeviceAccess restarted(storage);
    expect(restarted.restore() == Result::Applied && restarted.authorize(phone) == Result::Applied,
           "uncommitted removal does not silently alter the last durable snapshot");
}

void validation_and_freshness_order()
{
    MemoryStorage storage;
    BleDeviceAccess access(storage);
    const auto allowed = secure_link(phone_a);
    expect(access.restore() == Result::Applied && access.enroll(allowed, granted) == Result::Applied,
           "install simulated enrolled identity for F1/F2 integration");
    BleFreshness freshness({5, 6, 7}); // Synthetic host deadlines.
    const auto connection = freshness.connect();
    expect(connection.has_value(), "open the allowed freshness lifecycle");
    if (!connection) return;
    unsigned dispatches = 0;
    unsigned f1_f2_calls = 0;
    const std::uint8_t navigation[] = {1, 20, 0};
    const std::uint8_t invalid[] = {6, 20, 0};
    const auto receive = [&](const BleLinkEvidence& link, ConnectionId id, const std::uint8_t (&payload)[3],
                             MonotonicMilliseconds now) -> std::optional<FreshnessOutcome> {
        if (access.authorize(link) != Result::Applied) return std::nullopt;
        ++f1_f2_calls;
        const auto result = freshness.receive(id, BlePayloadKind::Navigation, payload, 3, now);
        if (result.outcome == FreshnessOutcome::Applied) ++dispatches;
        return result.outcome;
    };
    expect(receive(allowed, *connection, navigation, 0) == FreshnessOutcome::Applied &&
           freshness.navigation().is_valid(), "authorized valid input reaches F1/F2 and dispatch");
    expect(!receive(secure_link(phone_b), *connection, navigation, 100) && f1_f2_calls == 1,
           "unknown peer denied before validation or freshness mutation");
    expect(receive(allowed, *connection, invalid, 100) == FreshnessOutcome::RejectedPayload &&
           freshness.navigation().timestamp_ms == 0 && dispatches == 1, "F1 still rejects malformed authorized input");
    auto degraded = allowed;
    degraded.encrypted = false;
    expect(!receive(degraded, *connection, navigation, 2) && f1_f2_calls == 2,
           "loss of encryption denies further dispatch");
    expect(freshness.disconnect(*connection).cancel_remote_haptics &&
           !freshness.disconnect(*connection).cancel_remote_haptics, "adapter retirement cancels once");
    const auto reconnection = freshness.connect();
    expect(reconnection.has_value() && receive(allowed, *connection, navigation, 100) ==
           FreshnessOutcome::WrongConnection && !freshness.navigation().is_valid(),
           "F2 rejects retired callbacks even from an enrolled peer");
    if (!reconnection) return;
    expect(receive(allowed, *reconnection, navigation, 2) == FreshnessOutcome::Applied && dispatches == 2,
           "authenticated reconnect accepts valid input");
    expect(access.remove(phone_a, granted) == Result::Applied &&
           !receive(allowed, *reconnection, navigation, 3) && dispatches == 2,
           "removal gates an already-connected peer immediately");
    expect(freshness.disconnect(*reconnection).cancel_remote_haptics &&
           !freshness.navigation().is_valid(), "adapter invalidates F2 after revocation");
}

} // namespace

int main()
{
    enrollment_and_access();
    removal_and_restart();
    storage_failure_and_diagnostics();
    validation_and_freshness_order();
    std::cout << "BLE device access checks: " << cases << '\n';
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
