// The guarded memory door of the base (foundation/os/GuardedRegion.h).  It
// issues the raw primitive, and foundation/os/MapWords.h gives the words of
// the map.

#include <foundation/os/GuardedRegion.h>

#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Report.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

namespace detail {

struct GuardedRegionDoor {
    [[nodiscard]] static GuardedRegion build(char* first, std::size_t total_bytes) noexcept {
        return GuardedRegion{first, total_bytes};
    }
    [[nodiscard]] static FencedRegion build_fenced(char* first, core::ByteCount total_bytes) noexcept {
        return FencedRegion{first, total_bytes};
    }
};

// The source of the keys of the calls of this file (SyscallKey of
// foundation/os/Syscall.h).  A guarded region runs below each context, so no
// mint takes its keys from one.  The class is defined only in this file, so
// only this file makes its keys.  No object of the class exists.
class GuardedRegionKey final : ::foundation::NoObject<GuardedRegionKey> {
public:
    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }
};

}  // namespace detail

namespace {

// The largest usable count that the door takes: the rounding and the guards
// then stay inside a std::size_t.
constexpr std::size_t kLargestUsable = ~std::size_t{0} - 3 * kGuardBytes;

// The file descriptor of a map with no file.
constexpr int kNoFile = -1;

// The place of a map of the door.
enum class MapPlacement : std::uint8_t {
    // The kernel selects the range.
    anywhere,
    // The range starts at the address of the call, and the kernel replaces no
    // map (MAP_FIXED_NOREPLACE).
    fixed_no_replace,
};

// The map flags of a map at PLACEMENT.
[[nodiscard]] constexpr int map_flags_of(MapPlacement placement) noexcept {
    return placement == MapPlacement::fixed_no_replace ? kMapPrivateAnonymous | kMapFixedNoReplace
                                                       : kMapPrivateAnonymous;
}

// The usable bytes of a region of USABLE_BYTES: a multiple of kGuardBytes,
// and kGuardBytes for zero.  The caller refuses a count above kLargestUsable
// first.
[[nodiscard]] core::ByteCount round_usable(core::ByteCount usable_bytes) noexcept {
    return core::ByteCount{usable_bytes.raw() == 0
                               ? kGuardBytes
                               : core::align_up(usable_bytes.raw(), kGuardBytes)
                                     .expect("a usable size at most kLargestUsable fits in size_t after its rounding")};
}

// Maps the guard and the ROUNDED usable bytes with no access, at the address
// WANTED for the place PLACEMENT.  Then it gives read and write access to the
// usable bytes, and gives the region of the map.  A refused access unmaps the
// whole map and gives the error of the kernel.  Each raw call of a map of the
// door is here.
[[nodiscard]] core::Result<GuardedRegion, Errno> map_region(Word wanted, MapPlacement placement,
                                                            core::ByteCount rounded) noexcept {
    std::size_t const total = kGuardBytes + rounded.raw();
    CRUCIBLE_TRY(address, result_of(raw_syscall(detail::GuardedRegionKey::make_<Syscall::mmap>(), wanted, total,
                                                kProtectNone, map_flags_of(placement), kNoFile, 0)));
    char* const first = __builtin_bit_cast(char*, address);
    core::Result<std::uint64_t, Errno> const opened = result_of(raw_syscall(
        detail::GuardedRegionKey::make_<Syscall::mprotect>(), first + kGuardBytes, rounded.raw(), kProtectReadWrite));
    if (opened.is_err()) {
        static_cast<void>(raw_syscall(detail::GuardedRegionKey::make_<Syscall::munmap>(), first, total));
        return core::err(opened.err().value_or(Errno::enomem));
    }
    return detail::GuardedRegionDoor::build(first, total);
}

// Gives the USABLE bytes from FIRST the access ACCESS.
[[nodiscard]] core::Result<core::Unit, Errno> protect_usable(char* first, core::ByteCount usable,
                                                             RegionAccess access) noexcept {
    int const words = access == RegionAccess::ReadOnly ? kProtectRead : kProtectReadWrite;
    CRUCIBLE_TRY(answer, result_of(raw_syscall(detail::GuardedRegionKey::make_<Syscall::mprotect>(), first,
                                               usable.raw(), words)));
    static_cast<void>(answer);
    return core::Unit{};
}

// Unmaps a map of the door of TOTAL bytes from FIRST.  OWNER names the class of
// the region in the report of a refused unmap, which ends the process.  A region
// whose usable bytes have access has two kinds of pages, so it lies in no single
// mapping, and its unmap splits none.  A region after a refused access has one kind.
void unmap_whole(char* first, std::size_t total, core::TextView owner) noexcept {
    core::Result<std::uint64_t, Errno> const unmapped =
        result_of(raw_syscall(detail::GuardedRegionKey::make_<Syscall::munmap>(), first, total));
    if (unmapped.is_err()) {
        core::fatal("{}: the unmap of a map that the door made failed with the error {}.  The error 12 tells that the "
                    "process has its most mappings: raise vm.max_map_count, or lower the count of the mappings.  Each "
                    "other error names an address or a count that no map of the door has",
                    owner, static_cast<std::uint16_t>(unmapped.err().value_or(Errno::einval)));
    }
}

}  // namespace

core::Result<GuardedRegion, Errno> map_guarded_region(core::ByteCount usable_bytes) noexcept {
    if (usable_bytes.raw() > kLargestUsable) return core::err(Errno::enomem);
    return map_region(Word{}, MapPlacement::anywhere, round_usable(usable_bytes));
}

core::Result<GuardedRegion, Errno> map_guarded_region_at(RegionAddress first_usable,
                                                         core::ByteCount usable_bytes) noexcept {
    if (usable_bytes.raw() > kLargestUsable) return core::err(Errno::enomem);
    std::uint64_t const usable_at = static_cast<std::uint64_t>(first_usable);
    if (usable_at < kGuardBytes) return core::err(Errno::einval);
    char* const wanted = __builtin_bit_cast(char*, usable_at - kGuardBytes);
    CRUCIBLE_TRY(region, map_region(wanted, MapPlacement::fixed_no_replace, round_usable(usable_bytes)));
    // The row map_fixed_no_replace is of the need each_call, so each kernel
    // that the start-up check permits maps at the address or refuses.
    CRUCIBLE_FATAL_INVARIANT(region.address() == first_usable);
    return region;
}

GuardedRegion::~GuardedRegion() {
    if (first_ != nullptr) unmap_whole(first_, total_bytes_, "GuardedRegion");
}

core::Result<FencedRegion, Errno> map_fenced_region(core::ByteCount usable_bytes) noexcept {
    if (usable_bytes.raw() > kLargestUsable) return core::err(Errno::enomem);
    core::ByteCount const usable = round_usable(usable_bytes);
    core::ByteCount const total{usable.raw() + 2 * kGuardBytes};
    CRUCIBLE_TRY(address, result_of(raw_syscall(detail::GuardedRegionKey::make_<Syscall::mmap>(), Word{}, total.raw(),
                                                kProtectNone, map_flags_of(MapPlacement::anywhere), kNoFile, 0)));
    // The region owns the map from here, so a refused access unmaps it.
    FencedRegion region = detail::GuardedRegionDoor::build_fenced(__builtin_bit_cast(char*, address), total);
    CRUCIBLE_TRY(opened, protect_usable(region.data_mut(), usable, RegionAccess::ReadWrite));
    static_cast<void>(opened);
    return region;
}

core::Result<core::Unit, Errno> FencedRegion::set_access(RegionAccess access) noexcept {
    if (first_ == nullptr) return core::err(Errno::einval);
    if (access == access_) return core::Unit{};
    CRUCIBLE_TRY(changed, protect_usable(first_ + kGuardBytes, usable_bytes(), access));
    access_ = access;
    return changed;
}

FencedRegion::~FencedRegion() {
    if (first_ != nullptr) unmap_whole(first_, total_bytes_.raw(), "FencedRegion");
}

}  // namespace foundation::os
