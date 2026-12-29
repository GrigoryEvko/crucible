#pragma once

// The guarded memory door of the base: a run of read and write pages with a
// guard of no access below it.  Code that runs down past the first usable
// byte, as a stack does, then faults in the guard and does not write into
// other memory.
//
// map_guarded_region maps the guard and the usable pages in one private map
// with no file.  The whole map starts with no access, and a second call gives
// read and write access to the usable pages.  The destructor unmaps the whole
// map.  The region owns its map: it moves and it does not copy, so no two
// owners unmap one map.  keep_until_exit() gives up the map for a region that
// the process uses until it ends.
//
// Fixed map
//   address() gives the address of the first usable byte of a region as a
//   RegionAddress.  map_guarded_region_at maps a region whose first usable
//   byte is at that address, with MAP_FIXED_NOREPLACE.  The kernel replaces
//   no map: a map that holds a part of the range gives the error eexist, and
//   the kernel then maps nothing.  So a caller can map the range of a region
//   that ended, and a different map of the process cannot lose its pages.
//   The row map_fixed_no_replace of foundation/os/KernelFloor.h is of the
//   need each_call.  So each kernel that the start-up check permits maps at
//   the address or refuses, and a map at a different address ends the
//   process.
//
// The guard has kGuardBytes, a multiple of each page size of x86_64 and of
// aarch64 (4 KiB, 16 KiB and 64 KiB).  So the first usable byte is the first
// byte of a page, and the door reads no page size.  The door rounds the
// usable part up to a multiple of kGuardBytes too.
//
// Fenced region
//   map_fenced_region maps a region with a guard of kGuardBytes on each side
//   of its usable bytes.  An access below the first usable byte or past the
//   last one then faults, so a test sees each access past an end of a buffer
//   that ends at the last usable byte.  set_access of a FencedRegion makes the
//   usable bytes read-only, and gives the write access back.  A write into
//   read-only bytes faults.  The region of a FencedRegion moves and does not
//   copy, as a GuardedRegion does, and a source of a move holds no map.
//
// The door issues the raw primitive of foundation/os/Syscall.h.  In a build
// with ThreadSanitizer or AddressSanitizer the primitive gives the map and the
// unmap to the C library, so the sanitizer resets its shadow of the range (the
// sanitizers of foundation/os/Syscall.h).  mprotect stays raw, and it changes
// no state of a sanitizer.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  The door file
// is src/foundation/os/GuardedRegion.cpp, which issues raw_syscall.

#include <foundation/core/Choice.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

// The bytes of the guard below the usable pages of each region.
inline constexpr std::size_t kGuardBytes = std::size_t{64} * 1024;

// The address of the first usable byte of a region, as a number (the fixed
// map).  It names no object: a region that ended leaves its address, and a
// later map can take the address again.
enum class RegionAddress : std::uint64_t {
};

namespace detail {

// The one builder of a region over a map.  src/foundation/os/GuardedRegion.cpp
// defines it, so only the door makes a region.
struct GuardedRegionDoor;

}  // namespace detail

}  // namespace foundation::os

namespace foundation::core::detail::owner {

// The fields of a guarded region: the first byte of its map, which is the first byte
// of the guard, and the bytes of the map.  The two are null and zero when it holds no
// map.
struct GuardedRegionState {
    using owner_state_mark = OwnerStateMark;
    using facts = NoHeapStorage;
    static constexpr bool runs_element_code = false;

    char* first = nullptr;
    std::size_t total_bytes = 0;

    [[nodiscard]] static constexpr GuardedRegionState emptied(GuardedRegionState const& /*state*/) noexcept {
        return GuardedRegionState{};
    }
    [[nodiscard]] static constexpr bool is_emptied(GuardedRegionState const& state) noexcept {
        return state.first == nullptr;
    }

    // Unmaps the guard and the usable pages.  The empty state unmaps nothing.
    static void release(GuardedRegionState const& state) noexcept;
};

}  // namespace foundation::core::detail::owner

namespace foundation::os {

// The owner of one map with its guard.  The core of foundation/core/Owner.h gives the
// moves and the end, and the end unmaps the guard and the usable pages.  An Option of a
// region has the size of the region and no tag (the emptied niche of that header).
class GuardedRegion final : public core::OwnerCore<core::detail::owner::GuardedRegionState, GuardedRegion> {
    using State = core::detail::owner::GuardedRegionState;
    using Core = core::OwnerCore<State, GuardedRegion>;

public:
    GuardedRegion(GuardedRegion const&) = delete("two owners of one map would unmap it two times");
    GuardedRegion& operator=(GuardedRegion const&) = delete("two owners of one map would unmap it two times");
    GuardedRegion(GuardedRegion&&) noexcept = default;
    GuardedRegion& operator=(GuardedRegion&&) noexcept = default;
    ~GuardedRegion() = default;

    // The two doors of the emptied niche, for the Option alone.
    constexpr explicit GuardedRegion(core::emptied_key<GuardedRegion> const& /*key*/) noexcept {}
    [[nodiscard]] constexpr bool is_emptied(core::emptied_key<GuardedRegion> const& /*key*/) const noexcept {
        return State::is_emptied(state_);
    }

    // The first usable byte, above the guard.  A region that gave up its map
    // gives no byte.
    [[nodiscard]] char* data_mut() noexcept { return state_.first == nullptr ? nullptr : state_.first + kGuardBytes; }

    // The address of the first usable byte (the fixed map).  A region that
    // gave up its map gives the zero address.
    [[nodiscard]] RegionAddress address() const noexcept {
        return state_.first == nullptr ? RegionAddress{}
                                       : RegionAddress{__builtin_bit_cast(std::uint64_t, state_.first) + kGuardBytes};
    }

    // The count of the usable bytes, a multiple of kGuardBytes.
    [[nodiscard]] std::size_t usable_bytes() const noexcept {
        return state_.total_bytes == 0 ? 0 : state_.total_bytes - kGuardBytes;
    }

    // Gives up the map, and the map stays until the process ends.  Use it
    // only for memory that the process uses until its end, such as the
    // alternate signal stack of the thread that installs the signal handlers.
    void keep_until_exit() && noexcept { static_cast<void>(take_state_()); }

private:
    friend struct detail::GuardedRegionDoor;

    GuardedRegion(char* first, std::size_t total_bytes) noexcept : Core{State{first, total_bytes}} {}
};

// Maps USABLE_BYTES, rounded up to a multiple of kGuardBytes, above a guard
// of kGuardBytes.  A count that the rounding cannot hold gives Errno::enomem,
// as a map that the kernel refuses does.
[[nodiscard]] core::Result<GuardedRegion, Errno> map_guarded_region(core::ByteCount usable_bytes) noexcept;

// Maps a region of USABLE_BYTES, rounded as map_guarded_region rounds them,
// whose first usable byte is at FIRST_USABLE (the fixed map).  A map that
// holds a part of the range gives eexist, and the kernel maps nothing.  An
// address that is not the first byte of a page gives the einval of the
// kernel.  An address below kGuardBytes, which leaves no room for the guard,
// gives einval with no call.  A count that the rounding cannot hold gives
// enomem.
[[nodiscard]] core::Result<GuardedRegion, Errno> map_guarded_region_at(RegionAddress first_usable,
                                                                       core::ByteCount usable_bytes) noexcept;

// The access of the usable bytes of a FencedRegion.
enum class RegionAccess : std::uint8_t {
    ReadWrite = 0,
    ReadOnly = 1,
};

// A run of usable bytes with a guard on each side (the fenced region).  The
// region is the one owner of its map, and no door of it takes a pointer of a
// caller, so it states owns_its_storage{} of foundation/core/Owner.h.
class[[= core::owns_its_storage{}]] FencedRegion final {
public:
    FencedRegion(FencedRegion&& other) noexcept
        : first_{other.first_}, total_bytes_{other.total_bytes_}, access_{other.access_} {
        other.first_ = nullptr;
        other.total_bytes_ = core::ByteCount{0};
        other.access_ = RegionAccess::ReadOnly;
    }

    FencedRegion(FencedRegion const&) = delete("two owners of one map would unmap it two times");
    FencedRegion& operator=(FencedRegion const&) = delete("two owners of one map would unmap it two times");
    FencedRegion& operator=(FencedRegion&&) = delete("a region owns one map for its life and takes no other map");

    // Unmaps the two guards and the usable bytes.
    ~FencedRegion();

    // The first usable byte, for a write.  A region whose bytes are read-only,
    // and a region that gave up its map, give no byte.
    [[nodiscard]] char* data_mut() noexcept {
        return first_ == nullptr || access_ == RegionAccess::ReadOnly ? nullptr : first_ + kGuardBytes;
    }

    // The first usable byte, for a read.  A region that gave up its map gives
    // no byte.
    [[nodiscard]] char const* data() const noexcept { return first_ == nullptr ? nullptr : first_ + kGuardBytes; }

    // The address of the first usable byte, also while the bytes are
    // read-only.  A region that gave up its map gives the zero address.
    [[nodiscard]] RegionAddress address() const noexcept {
        return RegionAddress{__builtin_bit_cast(std::uint64_t, data())};
    }

    // The count of the usable bytes, a multiple of kGuardBytes, or zero for a
    // region that gave up its map.
    [[nodiscard]] core::ByteCount usable_bytes() const noexcept {
        return core::ByteCount{first_ == nullptr ? 0 : total_bytes_.raw() - 2 * kGuardBytes};
    }

    // The access of the usable bytes.
    [[nodiscard]] RegionAccess access() const noexcept { return access_; }

    // Gives the usable bytes the access ACCESS.  The bytes keep their values.
    // An access that the bytes have already costs no call.  A refused call
    // gives the error of the kernel, and the bytes keep their access.  A
    // region that gave up its map gives einval.
    [[nodiscard]] core::Result<core::Unit, Errno> set_access(RegionAccess access) noexcept;

private:
    friend struct detail::GuardedRegionDoor;

    FencedRegion(char* first, core::ByteCount total_bytes) noexcept : first_{first}, total_bytes_{total_bytes} {}

    char* first_ = nullptr;
    core::ByteCount total_bytes_{0};
    RegionAccess access_ = RegionAccess::ReadWrite;
};

// Maps USABLE_BYTES, rounded up to a multiple of kGuardBytes, with a guard of
// kGuardBytes below them and a guard of kGuardBytes above them.  The usable
// bytes read zero and take reads and writes.  A count that the rounding cannot
// hold gives Errno::enomem, as a map that the kernel refuses does.
[[nodiscard]] core::Result<FencedRegion, Errno> map_fenced_region(core::ByteCount usable_bytes) noexcept;

}  // namespace foundation::os
