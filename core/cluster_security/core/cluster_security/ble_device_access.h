
#ifndef MOTOSYNC_CORE_CLUSTER_SECURITY_BLE_DEVICE_ACCESS_H
#define MOTOSYNC_CORE_CLUSTER_SECURITY_BLE_DEVICE_ACCESS_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace motosync {

struct BondIdentity {
    std::array<std::uint8_t, 16> bytes{};
};

inline constexpr std::size_t max_enrolled_phones = 2;
using BleDeviceRegistry = std::array<std::optional<BondIdentity>, max_enrolled_phones>;

struct BleLinkEvidence {
    std::optional<BondIdentity> peer;
    bool bonded = false;
    bool encrypted = false;
    bool mitm_authenticated = false;
    bool secure_connections = false;
};

enum class OwnerApproval { Denied, Granted };

enum class DeviceAccessResult {
    Applied,
    AlreadyEnrolled,
    ApprovalRequired,
    UnverifiedLink,
    UnknownPeer,
    RegistryFull,
    InvalidIdentity,
    StorageUnavailable,
    StorageFailure,
    InvalidRegistry,
};

class BleDeviceStorage {
public:
    virtual ~BleDeviceStorage() = default;
    virtual bool load(BleDeviceRegistry& registry) noexcept = 0;
    virtual bool replace(const BleDeviceRegistry& registry) noexcept = 0;
};

class BleDeviceAccess {
public:
    static constexpr auto max_diagnostic_count = std::numeric_limits<std::uint16_t>::max();

    explicit BleDeviceAccess(BleDeviceStorage& storage) noexcept : storage_(storage) {}
    BleDeviceAccess(const BleDeviceAccess&) = delete;
    BleDeviceAccess& operator=(const BleDeviceAccess&) = delete;

    [[nodiscard]] DeviceAccessResult restore() noexcept;
    [[nodiscard]] DeviceAccessResult authorize(const BleLinkEvidence& link) noexcept;
    [[nodiscard]] DeviceAccessResult enroll(const BleLinkEvidence& link, OwnerApproval approval) noexcept;
    [[nodiscard]] DeviceAccessResult remove(const BondIdentity& peer, OwnerApproval approval) noexcept;
    [[nodiscard]] DeviceAccessResult reset(OwnerApproval approval) noexcept;

    [[nodiscard]] std::optional<BleDeviceRegistry> enrolled_devices() const noexcept;
    [[nodiscard]] std::uint16_t rejection_count(DeviceAccessResult reason) const noexcept;

private:
    enum class State { Unloaded, Ready, WriteFailed };

    [[nodiscard]] DeviceAccessResult finish(DeviceAccessResult result) noexcept;
    [[nodiscard]] DeviceAccessResult persist(const BleDeviceRegistry& replacement) noexcept;

    BleDeviceStorage& storage_;
    BleDeviceRegistry registry_{};
    State state_ = State::Unloaded;
    std::array<std::uint16_t, static_cast<std::size_t>(DeviceAccessResult::InvalidRegistry) + 1> counts_{};
};

} // namespace motosync

#endif

