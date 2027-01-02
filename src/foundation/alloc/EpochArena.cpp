// The cold bodies of the core of the epoch arenas
// (foundation/alloc/EpochArena.h): the reservation and the first commit of a
// mint, the commit of the next step, the end of an epoch, and the report of a
// make of an empty slot.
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

// Commits the first bytes of the reservation.  A commit of a prefix that holds a
// committed part changes no access of that part.
[[nodiscard]] core::Result<os::CommittedRange, os::Errno> try_commit_prefix_(os::Reservation& reservation,
                                                                             std::size_t bytes) noexcept {
    os::ReservedRange const prefix = reservation.range(range_start_(0), core::ByteCount{bytes})
                                         .expect("a prefix of whole pages of the reservation lies inside it");
    return reservation.commit(prefix);
}

// The same commit of wanted bytes, or of least bytes when the host refuses the first one.
[[nodiscard]] core::Result<os::CommittedRange, os::Errno>
try_commit_step_(os::Reservation& reservation, std::size_t wanted, std::size_t least) noexcept {
    core::Result<os::CommittedRange, os::Errno> committed = try_commit_prefix_(reservation, wanted);
    if (committed.is_ok() || least == wanted) return committed;
    return try_commit_prefix_(reservation, least);
}

}  // namespace

void refuse_empty_epoch_slot_() noexcept {
    core::fatal("a make of an empty slot of an epoch: a make or a move took the slot before.  Give each slot of a "
                "plan to one make, through std::move, and build no slot after a move of it.");
}

void refuse_planned_commit_(std::size_t bytes, core::Option<os::Errno> refusal) noexcept {
    core::fatal(
        "the host refused the commit of the {} bytes of the slots of a plan of an epoch arena, with {}.  Give "
        "the arena a first step that holds its plans, or raise the limit of committed memory of the host "
        "(vm.overcommit_memory or the commit limit).",
        bytes,
        core::enum_name_text(std::move(refusal).expect("a plan passes no budget, so only the host refuses its bytes")));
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

core::Result<EpochPages, os::Errno> EpochCore::try_map_(std::size_t budget, std::size_t first_step) noexcept {
    CRUCIBLE_TRY(reservation, os::reserve(core::ByteCount{budget}, os::ReserveAlignment::page));
    std::size_t const page = reservation.page_size().raw();
    std::size_t const step = core::min(round_up_(first_step, page), reservation.size().raw());
    CRUCIBLE_TRY(committed, try_commit_prefix_(reservation, step));
    return EpochPages{.reservation = std::move(reservation), .committed = committed};
}

EpochPages EpochCore::map_(std::size_t budget, std::size_t first_step) noexcept {
    core::Result<EpochPages, os::Errno> mapped = try_map_(budget, first_step);
    if (mapped.is_err()) [[unlikely]] {
        core::fatal("the host refused a reservation of {} bytes of address space for an epoch arena, or the commit of "
                    "its first {} bytes, with {}.  Raise the address-space limit of the process (ulimit -v) or the "
                    "limit of committed memory of the host (vm.overcommit_memory), or lower the budget of the tag of "
                    "the arena.",
                    budget, first_step, core::enum_name_text(mapped.err().expect("the test above found the error")));
    }
    return std::move(mapped).expect("the test above found the pages");
}

std::uint8_t* EpochCore::bump_slow_(std::size_t aligned, std::size_t bytes) noexcept {
    std::size_t const end = core::saturating_add(aligned, bytes);
    if (end > reserved_) {
        commit_refusal_ = core::none;
        return nullptr;
    }
    // The next step doubles the committed bytes, and holds the spend.  A
    // spend of more than the step commits up to its end.  Neither passes the
    // reservation.
    std::size_t const least = core::min(round_up_(end, page_), reserved_);
    std::size_t const wanted = core::min(core::max(least, core::saturating_add(committed_, committed_)), reserved_);
    core::Result<os::CommittedRange, os::Errno> step = try_commit_step_(reservation_, wanted, least);
    if (step.is_err()) [[unlikely]] {
        commit_refusal_ = step.err();
        return nullptr;
    }
    committed_range_ = std::move(step).expect("the test above found the committed range");
    std::size_t const next = committed_range_.size().raw();
    os::poison_bytes(base_ + committed_, next - committed_);
    committed_ = next;

    std::uint8_t* const storage = base_ + aligned;
    offset_ = end;
    os::unpoison_bytes(storage, bytes);
    return storage;
}

std::size_t EpochCore::count_epoch_(std::size_t touched) noexcept {
    row_most_ = core::max(row_most_, touched);
    ++row_epochs_;
    if (row_epochs_ < kEpochRow) return reserved_;
    std::size_t const most = core::max(row_most_, round_up_(kEpochRowFloor.raw(), page_));
    row_most_ = 0;
    row_epochs_ = 0;
    return most;
}

void EpochCore::end_epoch_() noexcept {
    std::size_t const touched = round_up_(offset_, page_);
    std::size_t const limit = core::min(round_up_(retained_limit_, page_), committed_);
    std::size_t const kept = core::min(count_epoch_(touched), limit);
    // The pages from kept to the end of the touched pages, of this epoch or
    // of an earlier one, give back their frames.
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
    commit_refusal_ = core::none;
    offset_ = 0;
}

std::size_t EpochCore::retained_bytes_() const noexcept { return core::max(resident_, round_up_(offset_, page_)); }

}  // namespace foundation::alloc::detail
