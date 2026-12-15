\#include "core/cluster_security/ble_device_access.h"\
\
\#include \<algorithm>\
\
namespace motosync {\
namespace {\
\
bool valid_identity(const BondIdentity& peer) noexcept\
{\
&#x20;   return peer.bytes != BondIdentity{}.bytes;\
}\
\
bool verified(const BleLinkEvidence& link) noexcept\
{\
&#x20;   return link.peer && valid_identity(\*link.peer) && link.bonded && link.encrypted &&\
&#x20;          link.mitm_authenticated && link.secure_connections;\
}\
\
auto find_peer(const BleDeviceRegistry& registry, const BondIdentity& peer) noexcept\
{\
&#x20;   return std::find_if(registry.begin(), registry.end(), [&peer]\(const auto& slot) {\
&#x20;       return slot && slot->bytes == peer.bytes;\
&#x20;   });\
}\
\
bool valid_registry(const BleDeviceRegistry& registry) noexcept\
{\
&#x20;   for (auto slot = registry.begin(); slot != registry.end(); ++slot) {\
&#x20;       if (\*slot && (!valid_identity(\*\*slot) || find_peer(registry, \*\*slot) != slot)) return false;\
&#x20;   }\
&#x20;   return true;\
}\
\
} // namespace\
\
DeviceAccessResult BleDeviceAccess::restore() noexcept\
{\
&#x20;   // A failed write may have committed. Require a trusted reset to reopen in\
&#x20;   // this instance. On startup, the adapter loads only durable snapshots.\
&#x20;   if (state\_ == State::WriteFailed) return finish(DeviceAccessResult::StorageUnavailable);\
&#x20;   state\_ = State::Unloaded;\
&#x20;   registry\_ = {};\
&#x20;   BleDeviceRegistry stored{};\
&#x20;   if (!storage\_.load(stored)) return finish(DeviceAccessResult::StorageFailure);\
&#x20;   if (!valid_registry(stored)) return finish(DeviceAccessResult::InvalidRegistry);\
&#x20;   registry\_ = stored;\
&#x20;   state\_ = State::Ready;\
&#x20;   return DeviceAccessResult::Applied;\
}\
\
DeviceAccessResult BleDeviceAccess::authorize(const BleLinkEvidence& link) noexcept\
{\
&#x20;   if (state\_ != State::Ready) return finish(DeviceAccessResult::StorageUnavailable);\
&#x20;   if (!verified(link)) return finish(DeviceAccessResult::UnverifiedLink);\
&#x20;   if (find_peer(registry\_, \*link.peer) == registry\_.end()) return finish(DeviceAccessResult::UnknownPeer);\
&#x20;   return DeviceAccessResult::Applied;\
}\
\
DeviceAccessResult BleDeviceAccess::enroll(const BleLinkEvidence& link, OwnerApproval approval) noexcept\
{\
&#x20;   if (approval != OwnerApproval::Granted) return finish(DeviceAccessResult::ApprovalRequired);\
&#x20;   if (state\_ != State::Ready) return finish(DeviceAccessResult::StorageUnavailable);\
&#x20;   if (!verified(link)) return finish(DeviceAccessResult::UnverifiedLink);\
&#x20;   if (find_peer(registry\_, \*link.peer) != registry\_.end()) return DeviceAccessResult::AlreadyEnrolled;\
\
&#x20;   auto replacement = registry\_;\
&#x20;   const auto free = std::find(replacement.begin(), replacement.end(), std::nullopt);\
&#x20;   if (free == replacement.end()) return finish(DeviceAccessResult::RegistryFull);\
&#x20;   \*free = link.peer;\
&#x20;   return persist(replacement);\
}\
\
DeviceAccessResult BleDeviceAccess::remove(const BondIdentity& peer, OwnerApproval approval) noexcept\
{\
&#x20;   if (approval != OwnerApproval::Granted) return finish(DeviceAccessResult::ApprovalRequired);\
&#x20;   if (state\_ != State::Ready) return finish(DeviceAccessResult::StorageUnavailable);\
&#x20;   if (!valid_identity(peer)) return finish(DeviceAccessResult::InvalidIdentity);\
\
&#x20;   const auto found = find_peer(registry\_, peer);\
&#x20;   if (found == registry\_.end()) return finish(DeviceAccessResult::UnknownPeer);\
&#x20;   auto replacement = registry\_;\
&#x20;   replacement[static_cast\<std::size_t>(found - registry\_.begin())].reset();\
&#x20;   return persist(replacement);\
}\
\
DeviceAccessResult BleDeviceAccess::reset(OwnerApproval approval) noexcept\
{\
&#x20;   if (approval != OwnerApproval::Granted) return finish(DeviceAccessResult::ApprovalRequired);\
&#x20;   return persist({});\
}\
\
std::optional\<BleDeviceRegistry> BleDeviceAccess::enrolled_devices() const noexcept\
{\
&#x20;   if (state\_ != State::Ready) return std::nullopt;\
&#x20;   return registry\_;\
}\
\
std::uint16_t BleDeviceAccess::rejection_count(DeviceAccessResult reason) const noexcept\
{\
&#x20;   const auto index = static_cast\<std::size_t>(reason);\
&#x20;   return index < counts\_.size() ? counts\_[index] : 0;\
}\
\
DeviceAccessResult BleDeviceAccess::finish(DeviceAccessResult result) noexcept\
{\
&#x20;   auto& count = counts\_[static_cast\<std::size_t>(result)];\
&#x20;   if (count < max_diagnostic_count) ++count;\
&#x20;   return result;\
}\
\
DeviceAccessResult BleDeviceAccess::persist(const BleDeviceRegistry& replacement) noexcept\
{\
&#x20;   if (!storage\_.replace(replacement)) {\
&#x20;       registry\_ = {};\
&#x20;       state\_ = State::WriteFailed;\
&#x20;       return finish(DeviceAccessResult::StorageFailure);\
&#x20;   }\
&#x20;   registry\_ = replacement;\
&#x20;   state\_ = State::Ready;\
&#x20;   return DeviceAccessResult::Applied;\
}\
\
} // namespace motosync
