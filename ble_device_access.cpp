#include "core/cluster_security/ble_device_access.h"

#include <algorithm>

namespace motosync {
namespace {

bool valid_identity(const BondIdentity& peer) noexcept
{
    return peer.bytes != BondIdentity{}.bytes;
}

bool verified(const BleLinkEvidence& link) noexcept
{
    return link.peer && valid_identity(*link.peer) && link.bonded && link.encrypted &&
           link.mitm_authenticated && link.secure_connections;
}

auto find_peer(const BleDeviceRegistry& registry, const BondIdentity& peer) noexcept
{
    return std::find_if(registry.begin(), registry.end(), [&peer](const auto& slot) {
        return slot && slot->bytes == peer.bytes;
    });
}

bool valid_registry(const BleDeviceRegistry& registry) noexcept
{
    for (auto slot = registry.begin(); slot != registry.end(); ++slot) {
        if (*slot && (!valid_identity(**slot) || find_peer(registry, **slot) != slot)) return false;
    }
    return true;
}

} // namespace

DeviceAccessResult BleDeviceAccess::restore() noexcept
{
    // A failed write may have committed. Require a trusted reset to reopen in
    // this instance. On startup, the adapter loads only durable snapshots.
    if (state_ == State::WriteFailed) return finish(DeviceAccessResult::StorageUnavailable);
    state_ = State::Unloaded;
    registry_ = {};
    BleDeviceRegistry stored{};
    if (!storage_.load(stored)) return finish(DeviceAccessResult::StorageFailure);
    if (!valid_registry(stored)) return finish(DeviceAccessResult::InvalidRegistry);
    registry_ = stored;
    state_ = State::Ready;
    return DeviceAccessResult::Applied;
}

DeviceAccessResult BleDeviceAccess::authorize(const BleLinkEvidence& link) noexcept
{
    if (state_ != State::Ready) return finish(DeviceAccessResult::StorageUnavailable);
    if (!verified(link)) return finish(DeviceAccessResult::UnverifiedLink);
    if (find_peer(registry_, *link.peer) == registry_.end()) return finish(DeviceAccessResult::UnknownPeer);
    return DeviceAccessResult::Applied;
}

DeviceAccessResult BleDeviceAccess::enroll(const BleLinkEvidence& link, OwnerApproval approval) noexcept
{
    if (approval != OwnerApproval::Granted) return finish(DeviceAccessResult::ApprovalRequired);
    if (state_ != State::Ready) return finish(DeviceAccessResult::StorageUnavailable);
    if (!verified(link)) return finish(DeviceAccessResult::UnverifiedLink);
    if (find_peer(registry_, *link.peer) != registry_.end()) return DeviceAccessResult::AlreadyEnrolled;

    auto replacement = registry_;
    const auto free = std::find(replacement.begin(), replacement.end(), std::nullopt);
    if (free == replacement.end()) return finish(DeviceAccessResult::RegistryFull);
    *free = link.peer;
    return persist(replacement);
}

DeviceAccessResult BleDeviceAccess::remove(const BondIdentity& peer, OwnerApproval approval) noexcept
{
    if (approval != OwnerApproval::Granted) return finish(DeviceAccessResult::ApprovalRequired);
    if (state_ != State::Ready) return finish(DeviceAccessResult::StorageUnavailable);
    if (!valid_identity(peer)) return finish(DeviceAccessResult::InvalidIdentity);

    const auto found = find_peer(registry_, peer);
    if (found == registry_.end()) return finish(DeviceAccessResult::UnknownPeer);
    auto replacement = registry_;
    replacement[static_cast<std::size_t>(found - registry_.begin())].reset();
    return persist(replacement);
}

DeviceAccessResult BleDeviceAccess::reset(OwnerApproval approval) noexcept
{
    if (approval != OwnerApproval::Granted) return finish(DeviceAccessResult::ApprovalRequired);
    return persist({});
}

std::optional<BleDeviceRegistry> BleDeviceAccess::enrolled_devices() const noexcept
{
    if (state_ != State::Ready) return std::nullopt;
    return registry_;
}

std::uint16_t BleDeviceAccess::rejection_count(DeviceAccessResult reason) const noexcept
{
    const auto index = static_cast<std::size_t>(reason);
    return index < counts_.size() ? counts_[index] : 0;
}

DeviceAccessResult BleDeviceAccess::finish(DeviceAccessResult result) noexcept
{
    auto& count = counts_[static_cast<std::size_t>(result)];
    if (count < max_diagnostic_count) ++count;
    return result;
}

DeviceAccessResult BleDeviceAccess::persist(const BleDeviceRegistry& replacement) noexcept
{
    if (!storage_.replace(replacement)) {
        registry_ = {};
        state_ = State::WriteFailed;
        return finish(DeviceAccessResult::StorageFailure);
    }
    registry_ = replacement;
    state_ = State::Ready;
    return DeviceAccessResult::Applied;
}

} // namespace motosync
