// The body of the door of the end of a range (foundation/os/RangeEnd.h).  It issues
// the raw primitive, and foundation/os/MapWords.h gives the words of the advice.  It
// holds no variable of its own: the table and the counts are process-wide.

#include <foundation/os/RangeEnd.h>

#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FlagAdmitted.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

namespace detail {

// The source of the keys of the calls of this file (SyscallKey of
// foundation/os/Syscall.h): the unmap of a range that waits, which has no owner with a
// key any more, and the advice for it.  The class is defined only in this file, so only
// this file makes its keys.  No object of the class exists.
class RangeEndKey final : ::foundation::NoObject<RangeEndKey> {
public:
    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }
};

// The table of the process and the count of the ranges with frames.  The libraries of a
// process share them, so an end in one library tries the ranges of the others.
CRUCIBLE_PROCESS_WIDE inline constinit RangeTable<kWaitingRanges, kFilePlaces> range_table{};
CRUCIBLE_PROCESS_WIDE inline constinit core::Atomic<std::uint32_t> ranges_with_frames{std::uint32_t{0}};
// The bytes with guard marks of the ranges that wait, at most kMarkedBytes (the late access).
CRUCIBLE_PROCESS_WIDE inline constinit core::Atomic<std::uint64_t> marked_bytes{std::uint64_t{0}};

}  // namespace detail

namespace {

// Gives the kernel an advice for a range.  False for a refusal.
[[nodiscard]] bool advise(std::uint64_t first, std::uint64_t bytes, int advice) noexcept {
    return unit_of(raw_syscall(detail::RangeEndKey::make_<Syscall::madvise>(), first, bytes, advice)).is_ok();
}

// Drops the frames of a range, also of one that a lock holds.  False when the kernel
// refused each advice.
[[nodiscard]] bool drop_frames(std::uint64_t first, std::uint64_t bytes) noexcept {
    if (advise(first, bytes, kAdviseDontNeed)) return true;
    bool const has_locked_advice = mint_flag_admitted<KernelFlag::advise_dont_need_locked>(running_kernel()).is_some();
    return has_locked_advice && advise(first, bytes, kAdviseDontNeedLocked);
}

// Takes at most wanted bytes from the ones that the waiting ranges can still mark.
[[nodiscard]] std::uint64_t claim_marked_bytes(std::uint64_t wanted) noexcept {
    std::uint64_t seen = detail::marked_bytes.load_acquire();
    for (;;) {
        std::uint64_t const claimed = core::min(wanted, kMarkedBytes.raw() - seen);
        if (claimed == 0) return 0;
        core::Result<core::Unit, core::CasRefusal<std::uint64_t>> const moved =
            detail::marked_bytes.cas_acq_rel(seen, seen + claimed);
        if (moved.is_ok()) return claimed;
        seen = moved.err().expect("a refused compare-and-swap holds the word that it read").observed;
    }
}

// Takes the frames of a range that stays mapped, with guard marks on its first bytes where
// the kernel has them (the late access).  A refusal of the marks, such as for a range with
// a lock, takes the frames alone.  False when frames stay.
[[nodiscard]] bool close_range(WaitingRange range) noexcept {
    bool const has_marks = mint_flag_admitted<KernelFlag::advise_guard_install>(running_kernel()).is_some();
    std::uint64_t const wanted = has_marks ? claim_marked_bytes(range.bytes()) : 0;
    std::uint64_t const marked = wanted != 0 && advise(range.first(), wanted, kAdviseGuardInstall) ? wanted : 0;
    if (marked == range.bytes()) return true;
    return drop_frames(range.first() + marked, range.bytes() - marked);
}

[[noreturn]] CRUCIBLE_COLD void die_refused_unmap(std::uint64_t bytes, core::TextView owner, Errno error) noexcept {
    core::fatal("{}: the kernel refused the unmap of {} bytes that the door mapped, with the error {}.  The error "
                "names an address or a count that no map of the door has",
                owner, bytes, static_cast<std::uint16_t>(error));
}

// Keeps a range whose unmap the kernel refused (the range that waits).
CRUCIBLE_COLD void keep_range(void* first, core::ByteCount bytes, RangeBacking backing) noexcept {
    std::uint64_t const address = __builtin_bit_cast(std::uint64_t, first);
    WaitingRange const range = WaitingRange::of(address, bytes.raw());
    if (range.is_none()) {
        // No place can name the range, so it gives its frames back and stays.
        if (!drop_frames(address, bytes.raw())) static_cast<void>(detail::ranges_with_frames.fetch_add_acq_rel(1U));
        detail::range_table.count_lost();
        return;
    }
    detail::range_table.keep(range, backing, [](WaitingRange closing) noexcept {
        if (!close_range(closing)) static_cast<void>(detail::ranges_with_frames.fetch_add_acq_rel(1U));
    });
}

// Tries the ranges that wait after an unmap that worked.
CRUCIBLE_COLD void try_waiting_ranges() noexcept {
    detail::range_table.try_again([](WaitingRange range) noexcept {
        core::Result<core::Unit, Errno> const unmapped =
            unit_of(raw_syscall(detail::RangeEndKey::make_<Syscall::munmap>(), range.first(), range.bytes()));
        if (unmapped.is_ok()) return true;
        Errno const refused = unmapped.err().value_or(Errno::einval);
        if (refused != Errno::enomem) die_refused_unmap(range.bytes(), "RangeEnd", refused);
        return false;
    });
    // No range waits, so no mark is left, and the next ones can have each byte again.
    if (detail::range_table.count_waiting() == 0) detail::marked_bytes.store_release(0);
}

}  // namespace

core::Result<core::Unit, Errno> unmap_range(SyscallKey<Syscall::munmap> key, void* first,
                                            core::ByteCount bytes) noexcept {
    core::Result<core::Unit, Errno> const unmapped = unit_of(raw_syscall(key, first, bytes.raw()));
    if (unmapped.is_ok() && detail::range_table.has_range()) [[unlikely]] {
        try_waiting_ranges();
    }
    return unmapped;
}

void end_range(SyscallKey<Syscall::munmap> key, void* first, core::ByteCount bytes, RangeBacking backing,
               core::TextView owner) noexcept {
    core::Result<core::Unit, Errno> const unmapped = unmap_range(key, first, bytes);
    if (unmapped.is_ok()) [[likely]] {
        return;
    }
    Errno const refused = unmapped.err().value_or(Errno::einval);
    if (refused != Errno::enomem) die_refused_unmap(bytes.raw(), owner, refused);
    keep_range(first, bytes, backing);
}

RangeEndCounts range_end_counts() noexcept {
    return RangeEndCounts{.waiting = detail::range_table.count_waiting(),
                          .lost = detail::range_table.lost(),
                          .kept_frames = detail::ranges_with_frames.load_acquire()};
}

}  // namespace foundation::os
