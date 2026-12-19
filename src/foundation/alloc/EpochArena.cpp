// The cold bodies of the core of the epoch arenas
// (foundation/alloc/EpochArena.h): the reservation and the first commit of a
// mint, the commit of the next step, the end of an epoch, and the reports of a
// spend past the budget and of a make of an empty slot.
//
// The file is in the door layer F0_doors of utils/rule-table.txt.  Each call
// of the kernel goes through a door of foundation/os/PageSource.h, so the
// file issues no system call of its own.

#include <foundation/alloc/EpochArena.h>

#include <foundation/core/Arithmetic.h>
#include <foundation/core/Report.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::alloc::detail {

namespace {

// bytes rounded up to a whole count of the unit, a power of two.  A sum past
// the largest size_t gives the largest whole count of the unit, which no
// budget reaches.
[[nodiscard]] std::size_t round_up_(std::size_t bytes, std::size_t unit) noexcept {
    return core::align_up(bytes, unit).value_or(~std::size_t{0} & ~(unit - 1));
}

// The start of a range of the reservation at offset bytes.
[[nodiscard]] os::RangeStart range_start_(std::size_t offset) noexcept {
    return core::side_as<os::side::RangeStart>(core::ByteCount{offset});
}

// Commits the first bytes of the reservation, or ends the process.  A commit
// of a prefix that holds a committed part changes no access of that part.
[[nodiscard]] os::CommittedRange commit_prefix_(os::Reservation& reservation, std::size_t bytes) noexcept {
    os::ReservedRange const prefix = reservation.range(range_start_(0), core::ByteCount{bytes})
                                         .expect("a prefix of whole pages of the reservation lies inside it");
    return reservation.commit(prefix).match(
        [](os::CommittedRange committed) noexcept { return committed; },
        [bytes](os::Errno error) noexcept -> os::CommittedRange {
            core::fatal("the host refused the commit of {} bytes of an epoch arena, with {}.  Raise the limit of "
                        "committed memory of the host (vm.overcommit_memory or the commit limit), or lower the "
                        "budget of the tag of the arena.",
                        bytes, core::enum_name_text(error));
        });
}

// Ends the process for a spend of an epoch that passes the budget of its tag.
[[noreturn, gnu::cold, gnu::noinline]] void refuse_epoch_spend_(std::size_t bytes, std::size_t spent,
                                                                std::size_t budget) noexcept {
    core::fatal("a spend of {} bytes of an epoch passes the budget of the tag of its arena: the epoch gave out {} of "
                "its {} bytes.  Raise epoch_budget() of the tag to the bound of its work, or refuse the work before "
                "the epoch opens.",
                bytes, spent, budget);
}

}  // namespace

void refuse_empty_epoch_slot_() noexcept {
    core::fatal("a make of an empty slot of an epoch: a make or a move took the slot before.  Give each slot of a "
                "plan to one make, through std::move, and build no slot after a move of it.");
}

EpochCore::EpochCore(os::Reservation&& reservation, os::CommittedRange committed) noexcept
    : reservation_{std::move(reservation)}, committed_range_{committed} {
    // first_of_ is a hidden friend of View, which the lookup of its arguments
    // finds.
    base_ = first_of_(core::detail::BaseLayerRead{}, reservation_.bytes_of(committed_range_));
    committed_ = committed_range_.size().raw();
    reserved_ = reservation_.size().raw();
    page_ = reservation_.page_size().raw();
    // Each byte that no bump gave out is not addressable in a build with
    // AddressSanitizer.
    os::poison_bytes(base_, committed_);
}

EpochCore EpochCore::open_(std::size_t budget, std::size_t first_step) noexcept {
    core::Result<os::Reservation, os::Errno> reserved =
        os::reserve(core::ByteCount{budget}, os::ReserveAlignment::page);
    if (reserved.is_err()) [[unlikely]] {
        core::fatal("the host refused a reservation of {} bytes of address space for an epoch arena, with {}.  "
                    "Raise the address-space limit of the process (ulimit -v), or lower the budget of the tag of the "
                    "arena.",
                    budget, core::enum_name_text(reserved.err().expect("the test above found the error")));
    }
    os::Reservation reservation = std::move(reserved).expect("the test above found the reservation");
    std::size_t const page = reservation.page_size().raw();
    std::size_t const step = core::min(round_up_(first_step, page), reservation.size().raw());
    os::CommittedRange const committed = commit_prefix_(reservation, step);
    return EpochCore{std::move(reservation), committed};
}

std::uint8_t* EpochCore::bump_slow_(std::size_t aligned, std::size_t bytes) noexcept {
    std::size_t const end = core::saturating_add(aligned, bytes);
    if (end > reserved_) [[unlikely]] {
        refuse_epoch_spend_(bytes, offset_, reserved_);
    }
    // The next step doubles the committed bytes, and holds the spend.  A
    // spend of more than the step commits up to its end.  Neither passes the
    // reservation.
    std::size_t const wanted = core::max(round_up_(end, page_), core::saturating_add(committed_, committed_));
    std::size_t const next = core::min(wanted, reserved_);
    committed_range_ = commit_prefix_(reservation_, next);
    os::poison_bytes(base_ + committed_, next - committed_);
    committed_ = next;

    std::uint8_t* const storage = base_ + aligned;
    offset_ = end;
    os::unpoison_bytes(storage, bytes);
    return storage;
}

void EpochCore::end_epoch_() noexcept {
    std::size_t const touched = round_up_(offset_, page_);
    std::size_t const kept = core::min(round_up_(retained_limit_, page_), committed_);
    // The pages from kept to the end of the touched pages, of this epoch or
    // of an earlier one with a larger limit, give back their frames.
    std::size_t const resident = core::max(touched, resident_);
    os::poison_bytes(base_, offset_);
    resident_ = resident;
    if (resident > kept) {
        os::CommittedRange const tail =
            reservation_.part_of(committed_range_, range_start_(kept), core::ByteCount{resident - kept})
                .expect("the touched pages lie inside the committed range of the arena");
        if (reservation_.decommit(tail, os::PurgeKind::dont_need).is_ok()) [[likely]] {
            resident_ = kept;
        } else {
            ++refused_decommits_;
        }
    }
    offset_ = 0;
}

std::size_t EpochCore::retained_bytes_() const noexcept { return core::max(resident_, round_up_(offset_, page_)); }

}  // namespace foundation::alloc::detail
