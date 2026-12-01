#pragma once

// Nothing here calls CUDA, HIP, cuFile, libibverbs or a kernel peer module.
// The registration and I/O entrypoints declared at the bottom prove the plan
// shape and then report deferral or unavailability.

#include <crucible/cog/CogIdentity.h>
#include <crucible/cog/OffloadTarget.h>
#include <crucible/cog/TargetCaps.h>
#include <fixy/Bits.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Qtt.h>
#include <fixy/Refined.h>
#include <fixy/Tagged.h>
#include <foundation/Pinned.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <type_traits>

namespace crucible::cntp::_wip::gpu_direct {

namespace wip_source {
struct GpuDirect {};
}  // namespace wip_source

// False: no driver registers a memory region and no storage I/O reaches a
// device.  The registration, deregistration, read and write calls return a
// deferral or an unavailable error for every plan.  Each of them carries a
// CRUCIBLE_STUB deprecation, so each call site sees the stub at compile time.
inline constexpr bool gpu_direct_backend_implemented = false;

enum class GpuDirectError : std::uint8_t {
    None = 0,
    ZeroGpuCog,
    ZeroPeerCog,
    NonGpuCog,
    NonNicCog,
    NonNvmeCog,
    MissingGpuRdmaCapability,
    MissingNicRdmaCapability,
    MissingGpuStorageCapability,
    PcieRootUnknown,
    PcieRootMismatch,
    NullGpuAddress,
    InvalidByteCount,
    InvalidAccess,
    PeerModuleUnavailable,
    RegistrationDeferred,
    VendorBackendUnavailable,
    StorageBackendUnavailable,
};

enum class MrAccessFlag : std::uint8_t {
    LocalRead = 1u << 0,
    LocalWrite = 1u << 1,
    RemoteRead = 1u << 2,
    RemoteWrite = 1u << 3,
    RemoteAtomic = 1u << 4,
};

[[nodiscard]] ::fixy::TextView gpu_direct_error_name(GpuDirectError error) noexcept;
[[nodiscard]] ::fixy::TextView mr_access_flag_name(MrAccessFlag flag) noexcept;

using GpuVirtualAddress = ::fixy::Refined<::fixy::non_zero, std::uintptr_t>;
// The bytes of a region or a transfer, at least one.
using GpuDirectByteCount = ::fixy::Positive<::fixy::ByteCount>;
using StorageByteOffset = std::uint64_t;
using PcieRootId = ::fixy::Tagged<std::uint16_t, ::fixy::tags::source::Vendor>;
using MrAccess = ::fixy::Bits<MrAccessFlag>;

inline constexpr std::uint16_t kUnknownPcieRootId = 0xffffu;

struct PeerPlacement {
    PcieRootId gpu_pcie_root = ::fixy::mint_tagged<::fixy::tags::source::Vendor>(kUnknownPcieRootId);
    PcieRootId peer_pcie_root = ::fixy::mint_tagged<::fixy::tags::source::Vendor>(kUnknownPcieRootId);
    // Set when a peer-to-peer bridge makes cross-root access legal.  Topology
    // discovery supplies this.  It is never inferred here.
    bool peer_bridge_present = false;
};

// The address and the byte count take no default.  A plan names the values
// that its caller admitted, so no plan exists before those values do.
struct GpuDirectMrPlan {
    cog::CogIdentity gpu{};
    cog::CogIdentity nic{};
    PeerPlacement placement{};
    GpuVirtualAddress gpu_base;
    GpuDirectByteCount bytes;
    MrAccess access{MrAccessFlag::LocalWrite, MrAccessFlag::RemoteWrite};
    bool peer_module_loaded = false;
    bool allow_backend_registration = false;
};

struct GpuDirectStoragePlan {
    cog::CogIdentity gpu{};
    cog::CogIdentity nvme{};
    PeerPlacement placement{};
    GpuVirtualAddress gpu_base;
    GpuDirectByteCount bytes;
    StorageByteOffset storage_offset_bytes = 0;
    bool storage_backend_loaded = false;
    bool allow_backend_io = false;
};

namespace detail {

class GpuDirectDoor;

// The key of the tag of a declared plan.  It has no public constructor, no
// copy and no move, and its one friend is the door of the two mints of a plan.
// So only that door writes it, as a prvalue at the keyed retag.
class GpuDirectKey {
    constexpr GpuDirectKey() noexcept = default;
    friend class GpuDirectDoor;

public:
    GpuDirectKey(GpuDirectKey const&) = delete("only the door of the mints of a plan writes the key, at the retag");
    GpuDirectKey(GpuDirectKey&&) = delete("only the door of the mints of a plan writes the key, at the retag");
    GpuDirectKey& operator=(GpuDirectKey const&) = delete("a key holds no value to assign");
    GpuDirectKey& operator=(GpuDirectKey&&) = delete("a key holds no value to assign");
    ~GpuDirectKey() = default;
};

}  // namespace detail

namespace declared {

// The tag of a plan that mint_gpu_direct_mr_plan or
// mint_gpu_direct_storage_plan checked: a keyed tag (fixy/Tagged.h), earned
// from the source tag of GPUDirect.  Only the door of the two mints writes its
// key, so each declared plan passed validate_mr_plan or validate_storage_plan,
// and no stub door reads the identities or the access of a plan again.  The
// address and the byte count are refined, so no plan holds a null address or
// no bytes.
struct GpuDirect {
    using retag_key = detail::GpuDirectKey;
    using earned_from = wip_source::GpuDirect;
};

}  // namespace declared

using DeclaredGpuDirectMrPlan = ::fixy::Tagged<GpuDirectMrPlan, declared::GpuDirect>;
using DeclaredGpuDirectStoragePlan = ::fixy::Tagged<GpuDirectStoragePlan, declared::GpuDirect>;

class GpuDirectMrRegistry;

// The handle of a memory region that a NIC reaches in GPU memory.  The
// constructor is private and the registry is its one door, so no caller
// holds a region that no registration made.  The door opens for no plan
// while no backend exists.  A handle names one region, so it moves and does
// not copy: a copy would let a second owner be minted from the first.
class GpuDirectMrHandle {
public:
    GpuDirectMrHandle(GpuDirectMrHandle const&) = delete("a memory region handle names one registered region");
    GpuDirectMrHandle&
    operator=(GpuDirectMrHandle const&) = delete("a memory region handle names one registered region");
    GpuDirectMrHandle(GpuDirectMrHandle&&) noexcept = default;
    GpuDirectMrHandle& operator=(GpuDirectMrHandle&&) noexcept = default;
    ~GpuDirectMrHandle() = default;

    [[nodiscard]] constexpr cog::Uuid gpu_uuid() const noexcept { return gpu_uuid_; }
    [[nodiscard]] constexpr cog::Uuid nic_uuid() const noexcept { return nic_uuid_; }
    [[nodiscard]] constexpr GpuVirtualAddress gpu_base() const noexcept { return gpu_base_; }
    [[nodiscard]] constexpr GpuDirectByteCount bytes() const noexcept { return bytes_; }
    [[nodiscard]] constexpr MrAccess access() const noexcept { return access_; }

private:
    constexpr GpuDirectMrHandle(cog::Uuid gpu_uuid, cog::Uuid nic_uuid, GpuVirtualAddress gpu_base,
                                GpuDirectByteCount bytes, MrAccess access) noexcept
        : gpu_uuid_{gpu_uuid}, nic_uuid_{nic_uuid}, gpu_base_{gpu_base}, bytes_{bytes}, access_{access} {}

    friend class GpuDirectMrRegistry;

    cog::Uuid gpu_uuid_{};
    cog::Uuid nic_uuid_{};
    GpuVirtualAddress gpu_base_;
    GpuDirectByteCount bytes_;
    MrAccess access_{};
};

using OwnedGpuDirectMr = ::fixy::Linear<GpuDirectMrHandle>;

template <class Ctx>
concept CtxFitsGpuDirectMint = ::foundation::effects::IsExecCtx<Ctx>
                            && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Init>;

[[nodiscard]] constexpr ::fixy::Result<GpuVirtualAddress, GpuDirectError>
admit_gpu_virtual_address(std::uintptr_t address) noexcept {
    return ::fixy::admit_refined<::fixy::non_zero>(address, GpuDirectError::NullGpuAddress);
}

[[nodiscard]] constexpr ::fixy::Result<GpuDirectByteCount, GpuDirectError>
admit_gpu_direct_bytes(std::uint64_t bytes) noexcept {
    return ::fixy::admit_refined<::fixy::positive>(::fixy::ByteCount{bytes}, GpuDirectError::InvalidByteCount);
}

[[nodiscard]] constexpr MrAccess mrc_write_access() noexcept {
    return MrAccess{MrAccessFlag::LocalWrite, MrAccessFlag::RemoteWrite};
}

[[nodiscard]] constexpr bool access_valid(MrAccess access) noexcept { return !access.none(); }

[[nodiscard]] constexpr bool placement_compatible(PeerPlacement placement) noexcept {
    return placement.peer_bridge_present || placement.gpu_pcie_root.value() == placement.peer_pcie_root.value();
}

[[nodiscard]] constexpr bool placement_known(PeerPlacement placement) noexcept {
    return placement.gpu_pcie_root.value() != kUnknownPcieRootId
        && placement.peer_pcie_root.value() != kUnknownPcieRootId;
}

// A GPU that takes part in peer DMA with a NIC advertises GPUDirect RDMA.
inline constexpr cog::OffloadTargetRefusals<GpuDirectError> gpu_rdma_target_refusals{
    .undiscovered = GpuDirectError::ZeroGpuCog,
    .wrong_kind = GpuDirectError::NonGpuCog,
    .missing_feature = GpuDirectError::MissingGpuRdmaCapability,
};

// A GPU that takes part in peer DMA with an NVMe device advertises
// GPUDirect Storage.
inline constexpr cog::OffloadTargetRefusals<GpuDirectError> gpu_storage_target_refusals{
    .undiscovered = GpuDirectError::ZeroGpuCog,
    .wrong_kind = GpuDirectError::NonGpuCog,
    .missing_feature = GpuDirectError::MissingGpuStorageCapability,
};

// The NIC port of a peer DMA advertises GPUDirect RDMA too.
inline constexpr cog::OffloadTargetRefusals<GpuDirectError> nic_rdma_target_refusals{
    .undiscovered = GpuDirectError::ZeroPeerCog,
    .wrong_kind = GpuDirectError::NonNicCog,
    .missing_feature = GpuDirectError::MissingNicRdmaCapability,
};

// An NVMe peer has no capability schema, so its check reads the identity
// alone.
inline constexpr cog::CogTargetRefusals<GpuDirectError> nvme_target_refusals{
    .undiscovered = GpuDirectError::ZeroPeerCog,
    .wrong_kind = GpuDirectError::NonNvmeCog,
};

[[nodiscard]] constexpr ::fixy::Result<::fixy::Unit, GpuDirectError>
validate_gpu_for_rdma(cog::CogIdentity const& gpu, cog::GpuTargetCaps const& caps) noexcept {
    return cog::validate_offload_target<cog::GpuFeature::GpuDirectRdma, cog::CogKind::Gpu>(gpu, caps,
                                                                                           gpu_rdma_target_refusals);
}

[[nodiscard]] constexpr ::fixy::Result<::fixy::Unit, GpuDirectError>
validate_gpu_for_storage(cog::CogIdentity const& gpu, cog::GpuTargetCaps const& caps) noexcept {
    return cog::validate_offload_target<cog::GpuFeature::GpuDirectStorage, cog::CogKind::Gpu>(
        gpu, caps, gpu_storage_target_refusals);
}

[[nodiscard]] constexpr ::fixy::Result<::fixy::Unit, GpuDirectError>
validate_nic_for_rdma(cog::CogIdentity const& nic, cog::NicPortTargetCaps const& caps) noexcept {
    return cog::validate_offload_target<cog::NicFeature::GpuDirectRdma, cog::CogKind::NicPort>(
        nic, caps, nic_rdma_target_refusals);
}

[[nodiscard]] constexpr ::fixy::Result<::fixy::Unit, GpuDirectError>
validate_nvme_peer(cog::CogIdentity const& nvme) noexcept {
    return cog::validate_cog_target<cog::CogKind::NvmeNamespace, cog::CogKind::NvmeDrive>(nvme, nvme_target_refusals);
}

[[nodiscard]] constexpr ::fixy::Result<::fixy::Unit, GpuDirectError>
check_gpu_nic_compat(cog::CogIdentity const& gpu, cog::GpuTargetCaps const& gpu_caps, cog::CogIdentity const& nic,
                     cog::NicPortTargetCaps const& nic_caps, PeerPlacement placement) noexcept {
    CRUCIBLE_TRY(_, validate_gpu_for_rdma(gpu, gpu_caps));
    CRUCIBLE_TRY(_, validate_nic_for_rdma(nic, nic_caps));
    if (!placement.peer_bridge_present && !placement_known(placement)) {
        return ::fixy::err(GpuDirectError::PcieRootUnknown);
    }
    if (!placement_compatible(placement)) {
        return ::fixy::err(GpuDirectError::PcieRootMismatch);
    }
    return ::fixy::Unit{};
}

// The address and the byte count of a plan are refined, and each door that
// makes them runs the predicate, so the two checks of a plan read neither.
// A trusted mint of either value takes the key of mint_trusted_refinement_key,
// and the door-use row of that key names no file of a GPUDirect plan.
[[nodiscard]] constexpr ::fixy::Result<::fixy::Unit, GpuDirectError>
validate_mr_plan(GpuDirectMrPlan const& plan, cog::GpuTargetCaps const& gpu_caps,
                 cog::NicPortTargetCaps const& nic_caps) noexcept {
    CRUCIBLE_TRY(_, check_gpu_nic_compat(plan.gpu, gpu_caps, plan.nic, nic_caps, plan.placement));
    if (!access_valid(plan.access)) {
        return ::fixy::err(GpuDirectError::InvalidAccess);
    }
    return ::fixy::Unit{};
}

[[nodiscard]] constexpr ::fixy::Result<::fixy::Unit, GpuDirectError>
validate_storage_plan(GpuDirectStoragePlan const& plan, cog::GpuTargetCaps const& gpu_caps) noexcept {
    CRUCIBLE_TRY(_, validate_gpu_for_storage(plan.gpu, gpu_caps));
    CRUCIBLE_TRY(_, validate_nvme_peer(plan.nvme));
    if (!plan.placement.peer_bridge_present && !placement_known(plan.placement)) {
        return ::fixy::err(GpuDirectError::PcieRootUnknown);
    }
    if (!placement_compatible(plan.placement)) {
        return ::fixy::err(GpuDirectError::PcieRootMismatch);
    }
    return ::fixy::Unit{};
}

template <class Ctx>
    requires CtxFitsGpuDirectMint<Ctx>
[[nodiscard]] constexpr ::fixy::Result<DeclaredGpuDirectMrPlan, GpuDirectError>
mint_gpu_direct_mr_plan(Ctx const& ctx, cog::CogIdentity gpu, cog::GpuTargetCaps const& gpu_caps, cog::CogIdentity nic,
                        cog::NicPortTargetCaps const& nic_caps, PeerPlacement placement, GpuVirtualAddress gpu_base,
                        GpuDirectByteCount bytes, MrAccess access = mrc_write_access(), bool peer_module_loaded = false,
                        bool allow_backend_registration = false) noexcept;

template <class Ctx>
    requires CtxFitsGpuDirectMint<Ctx>
[[nodiscard]] constexpr ::fixy::Result<DeclaredGpuDirectStoragePlan, GpuDirectError>
mint_gpu_direct_storage_plan(Ctx const& ctx, cog::CogIdentity gpu, cog::GpuTargetCaps const& gpu_caps,
                             cog::CogIdentity nvme, PeerPlacement placement, GpuVirtualAddress gpu_base,
                             GpuDirectByteCount bytes, StorageByteOffset storage_offset_bytes = 0,
                             bool storage_backend_loaded = false, bool allow_backend_io = false) noexcept;

namespace detail {

// The door of the two mints of a plan: the one class that writes the key of
// declared::GpuDirect.  Its one member is private, and the two mints are its
// friends.  O(1): the retag moves the plan.
class GpuDirectDoor {
    template <class Plan>
    [[nodiscard]] static constexpr ::fixy::Tagged<Plan, declared::GpuDirect> declare_(Plan plan) noexcept {
        return ::fixy::retag<declared::GpuDirect>(::fixy::mint_tagged<wip_source::GpuDirect>(plan), GpuDirectKey{});
    }

    template <class Ctx>
        requires CtxFitsGpuDirectMint<Ctx>
    friend constexpr ::fixy::Result<DeclaredGpuDirectMrPlan, GpuDirectError>
    crucible::cntp::_wip::gpu_direct::mint_gpu_direct_mr_plan(
        Ctx const& ctx, cog::CogIdentity gpu, cog::GpuTargetCaps const& gpu_caps, cog::CogIdentity nic,
        cog::NicPortTargetCaps const& nic_caps, PeerPlacement placement, GpuVirtualAddress gpu_base,
        GpuDirectByteCount bytes, MrAccess access, bool peer_module_loaded, bool allow_backend_registration) noexcept;
    template <class Ctx>
        requires CtxFitsGpuDirectMint<Ctx>
    friend constexpr ::fixy::Result<DeclaredGpuDirectStoragePlan, GpuDirectError>
    crucible::cntp::_wip::gpu_direct::mint_gpu_direct_storage_plan(
        Ctx const& ctx, cog::CogIdentity gpu, cog::GpuTargetCaps const& gpu_caps, cog::CogIdentity nvme,
        PeerPlacement placement, GpuVirtualAddress gpu_base, GpuDirectByteCount bytes,
        StorageByteOffset storage_offset_bytes, bool storage_backend_loaded, bool allow_backend_io) noexcept;
};

}  // namespace detail

template <class Ctx>
    requires CtxFitsGpuDirectMint<Ctx>
[[nodiscard]] constexpr ::fixy::Result<DeclaredGpuDirectMrPlan, GpuDirectError>
mint_gpu_direct_mr_plan(Ctx const&, cog::CogIdentity gpu, cog::GpuTargetCaps const& gpu_caps, cog::CogIdentity nic,
                        cog::NicPortTargetCaps const& nic_caps, PeerPlacement placement, GpuVirtualAddress gpu_base,
                        GpuDirectByteCount bytes, MrAccess access, bool peer_module_loaded,
                        bool allow_backend_registration) noexcept {
    const GpuDirectMrPlan plan{
        .gpu = gpu,
        .nic = nic,
        .placement = placement,
        .gpu_base = gpu_base,
        .bytes = bytes,
        .access = access,
        .peer_module_loaded = peer_module_loaded,
        .allow_backend_registration = allow_backend_registration,
    };
    CRUCIBLE_TRY(_, validate_mr_plan(plan, gpu_caps, nic_caps));
    return detail::GpuDirectDoor::declare_(plan);
}

template <class Ctx>
    requires CtxFitsGpuDirectMint<Ctx>
[[nodiscard]] constexpr ::fixy::Result<DeclaredGpuDirectStoragePlan, GpuDirectError>
mint_gpu_direct_storage_plan(Ctx const&, cog::CogIdentity gpu, cog::GpuTargetCaps const& gpu_caps,
                             cog::CogIdentity nvme, PeerPlacement placement, GpuVirtualAddress gpu_base,
                             GpuDirectByteCount bytes, StorageByteOffset storage_offset_bytes,
                             bool storage_backend_loaded, bool allow_backend_io) noexcept {
    const GpuDirectStoragePlan plan{
        .gpu = gpu,
        .nvme = nvme,
        .placement = placement,
        .gpu_base = gpu_base,
        .bytes = bytes,
        .storage_offset_bytes = storage_offset_bytes,
        .storage_backend_loaded = storage_backend_loaded,
        .allow_backend_io = allow_backend_io,
    };
    CRUCIBLE_TRY(_, validate_storage_plan(plan, gpu_caps));
    return detail::GpuDirectDoor::declare_(plan);
}

// The registry is the one door of a region handle.  A region that a
// registration returns is owned once, and a deregistration consumes it.
class GpuDirectMrRegistry : public ::foundation::Pinned<GpuDirectMrRegistry> {
public:
    GpuDirectMrRegistry() = default;

    [[nodiscard, deprecated("CRUCIBLE_STUB: no driver registers the region. A valid plan returns "
                            "PeerModuleUnavailable, RegistrationDeferred or VendorBackendUnavailable")]]
    ::fixy::Result<OwnedGpuDirectMr, GpuDirectError> register_gpu_memory(DeclaredGpuDirectMrPlan plan) noexcept;

    [[nodiscard, deprecated("CRUCIBLE_STUB: no driver deregisters the region. A valid handle returns "
                            "VendorBackendUnavailable")]]
    ::fixy::Result<::fixy::Unit, GpuDirectError> deregister_gpu_memory(OwnedGpuDirectMr memory) noexcept;
};

[[nodiscard, deprecated("CRUCIBLE_STUB: no driver registers the region. A valid plan returns "
                        "PeerModuleUnavailable, RegistrationDeferred or VendorBackendUnavailable")]]
::fixy::Result<OwnedGpuDirectMr, GpuDirectError> register_gpu_memory(DeclaredGpuDirectMrPlan plan) noexcept;

[[nodiscard, deprecated("CRUCIBLE_STUB: no driver deregisters the region. A valid handle returns "
                        "VendorBackendUnavailable")]]
::fixy::Result<::fixy::Unit, GpuDirectError> deregister_gpu_memory(OwnedGpuDirectMr memory) noexcept;

[[nodiscard, deprecated("CRUCIBLE_STUB: no storage I/O reaches the device. A valid plan returns "
                        "StorageBackendUnavailable")]]
::fixy::Result<::fixy::Unit, GpuDirectError> read_from_nvme(DeclaredGpuDirectStoragePlan plan) noexcept;

[[nodiscard, deprecated("CRUCIBLE_STUB: no storage I/O reaches the device. A valid plan returns "
                        "StorageBackendUnavailable")]]
::fixy::Result<::fixy::Unit, GpuDirectError> write_to_nvme(DeclaredGpuDirectStoragePlan plan) noexcept;

}  // namespace crucible::cntp::_wip::gpu_direct
