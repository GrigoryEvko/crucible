// The cold bodies of the large blocks of the heap door (foundation/alloc/LargeBlocks.h): the reservation, the growth
// of a space, the waits for a turn, the clear of old bytes, and the calls of the purge.  This file holds no variable:
// each mutable word is a field of a LargeBlocks.

#include <foundation/alloc/LargeBlocks.h>

#include <foundation/Platform.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/LargeSpace.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Root.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/os/CpuNode.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/MemoryLevel.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>
#include <foundation/os/SpinHint.h>
#include <foundation/os/WaitEngine.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::alloc {

namespace {

// The turns of one step of the purge.  Each one covers a bounded walk of a space (LargeSpace::step_pass).
constexpr std::uint32_t kTurnsOfPurge = 64;

// The looks of a take at the start of another thread.  The looks of a back-off come about 4 us apart, so all of them take
// about 4 ms, which is ten times as long as a start.
constexpr std::uint32_t kLooksOfStart = 1000;

// The looks of a step at a turn that another thread has: some tens of microseconds, and a turn with no call of the kernel
// lasts less than one.
constexpr std::uint32_t kLooksOfPurge = 2000;

[[nodiscard]] os::ReservedRange part_of(os::Reservation const& range, std::uint64_t offset,
                                        std::uint64_t bytes) noexcept {
    return range.range(os::RangeStart{core::ByteCount{offset}}, core::ByteCount{bytes})
        .expect("each part of a space lies in the reservation");
}

// An open part of the reservation for a call that needs its frames.  The commit issues no call (the closed parts of
// foundation/os/PageSource.h).
[[nodiscard]] os::CommittedRange committed_part(os::Reservation& range, std::uint64_t offset,
                                                std::uint64_t bytes) noexcept {
    return range.commit(part_of(range, offset, bytes)).expect("the commit of this reservation has no call to refuse");
}

}  // namespace

// The clear goes past the caches from the start of a clear of the host on (foundation/os/StreamStart.h), by the bytes of
// all its runs.
AddressWord LargeBlocks::take_zeroed(core::ByteCount bytes, TakeBesideStart beside_start) noexcept {
    OldRuns old{};
    AddressWord const block = take_<OldRuns&>(bytes, old, beside_start);
    if (!holds(block)) return block;
    auto const first =
        core::wrapping_narrow<std::uint32_t>((static_cast<std::uint64_t>(block) - first_address_()) / kGranuleBytes);
    std::uint32_t const written = spaces_[first / kSpaceGranules].written_in_slot(first);
    if (written != 0 && clear_slot_(block, bytes, written, old)) return block;
    clear_old_(block, bytes, old);
    return block;
}

bool LargeBlocks::clear_slot_(AddressWord block, core::ByteCount bytes, std::uint32_t written,
                              OldRuns const& old) noexcept {
    std::uint32_t count = 0;
    old.each([&count](GranuleRun run) noexcept { count += run.count; });
    // The habit asked about a page an eighth of the written part behind that part, and it knows of no write from there on.
    std::uint32_t const kept = written + written / 8;
    if (count <= kept) return false;
    os::Reservation& range = *reservation_.get();
    std::uint64_t const offset = static_cast<std::uint64_t>(block) - first_address_();
    os::CommittedRange const rest =
        committed_part(range, offset + kept * kGranuleBytes, std::uint64_t{count - kept} * kGranuleBytes);
    if (range.decommit(rest, os::PurgeKind::dont_need).is_err()) return false;
    OldRuns front{};
    front.add_run(GranuleRun{core::wrapping_narrow<std::uint32_t>(offset / kGranuleBytes), kept});
    clear_old_(block, bytes, front);
    return true;
}

void LargeBlocks::clear_old_(AddressWord block, core::ByteCount bytes, OldRuns const& old) const noexcept {
    std::uint64_t const end = static_cast<std::uint64_t>(block) + bytes.raw();
    std::uint64_t const base = first_address_();
    std::uint64_t whole = 0;
    old.each([&whole](GranuleRun run) noexcept { whole += run.count * kGranuleBytes; });
    bool const is_small = whole < os::memory_clear_bytes();
    old.each([base, end, is_small](GranuleRun run) noexcept {
        std::uint64_t const first = base + run.first * kGranuleBytes;
        std::size_t const count = core::min(run.count * kGranuleBytes, std::size_t{end - first});
        if (is_small) {
            os::fill_run<os::StoreClass::through_caches>(bytes_at_(first), std::uint8_t{0}, count);
        } else {
            os::fill_run<os::StoreClass::past_caches>(bytes_at_(first), std::uint8_t{0}, count);
        }
    });
}

std::uint32_t LargeBlocks::wait_for_space_(std::uint32_t group) noexcept {
    std::uint32_t const first = group * kSpacesOfNode;
    os::BackOffTurns backoff = os::BackOffTurns::first();
    for (;;) {
        // A signal handler can fork during the wait, so each round asks for the mark of its process.
        TurnMark const own = own_mark_();
        std::uint32_t lost = 0;
        for (std::uint32_t space = first; space != first + kSpacesOfNode; ++space) {
            LargeSpace& asked = spaces_[space];
            if (asked.has_lost_turn(own)) {
                ++lost;
                continue;
            }
            for (std::uint32_t look = 0; look < kPatience; ++look) {
                if (asked.try_take_turn(own)) return space;
                CRUCIBLE_SPIN_PAUSE;
            }
        }
        if (lost == kSpacesOfNode) return kSpaceCount;
        // Each space of the node has a thread in its turn, so this thread leaves its CPU to them.
        auto const has_free_turn = [&spaces = spaces_, first]() noexcept {
            for (std::uint32_t space = first; space != first + kSpacesOfNode; ++space)
                if (spaces[space].has_free_turn()) return true;
            return false;
        };
        os::WaitEngine::back_off_until(os::SpinSite::root_start, backoff, has_free_turn);
    }
}

bool LargeBlocks::wait_for_turn_(LargeSpace& space) noexcept {
    os::BackOffTurns backoff = os::BackOffTurns::first();
    for (;;) {
        TurnMark const own = own_mark_();
        if (space.try_take_turn(own)) return true;
        if (space.has_lost_turn(own)) return false;
        auto const is_free = [&space]() noexcept { return space.has_free_turn(); };
        os::WaitEngine::back_off_until(os::SpinSite::root_start, backoff, is_free);
    }
}

bool LargeBlocks::take_turn_soon_(LargeSpace& space) noexcept {
    TurnMark const own = own_mark_();
    if (space.has_lost_turn(own)) return false;
    for (std::uint32_t look = 0; look < kLooksOfPurge; ++look) {
        if (space.try_take_turn(own)) return true;
        CRUCIBLE_SPIN_PAUSE;
    }
    return false;
}

LargeBlocks::Found LargeBlocks::take_elsewhere_(std::uint32_t first, std::uint32_t count, TurnMark own) noexcept {
    std::uint32_t const group = first / kSpacesOfNode * kSpacesOfNode;
    std::uint32_t const others = started_.load_acquire() & ~(1U << first);
    std::uint32_t const near = ((1U << kSpacesOfNode) - 1) << group;
    for (std::uint32_t rest = others & near; rest != 0; rest &= rest - 1) {
        auto const index = core::wrapping_narrow<std::uint32_t>(core::countr_zero(rest));
        LargeSpace& other = spaces_[index];
        if (!other.try_take_turn(own)) continue;
        other.drain();
        FreePlace place = other.take(count);
        if (!place.is_empty()) {
            spaces_[first].end_turn();
            return Found{index, std::move(place)};
        }
        other.end_turn();
    }
    for (std::uint32_t far = others & ~near; far != 0; far &= far - 1) {
        auto const index = core::wrapping_narrow<std::uint32_t>(core::countr_zero(far));
        if (!spaces_[index].try_take_turn(own)) continue;
        FreePlace place = take_warm_(index, count);
        if (!place.is_empty()) {
            spaces_[first].end_turn();
            return Found{index, std::move(place)};
        }
        spaces_[index].end_turn();
    }
    // The first space grows, and only when it is full or closed, the next one does.
    for (std::uint32_t step = 0; step != kSpacesOfNode; ++step) {
        std::uint32_t const index = group + (first - group + step) % kSpacesOfNode;
        if (index != first && !spaces_[index].try_take_turn(own)) continue;
        FreePlace place = grow_(index, count);
        if (!place.is_empty()) {
            if (index != first) spaces_[first].end_turn();
            return Found{index, std::move(place)};
        }
        if (index != first) spaces_[index].end_turn();
    }
    spaces_[first].end_turn();
    return Found{};
}

FreePlace LargeBlocks::take_warm_(std::uint32_t index, std::uint32_t count) noexcept {
    LargeSpace& space = spaces_[index];
    space.drain();
    FreePlace place = space.take(count);
    if (!place.is_empty()) {
        if (space.has_most_frames(place)) return place;
        space.put_back(std::move(place));
        return FreePlace{};
    }
    // The hole at the end of the space can be too short alone, and a growth makes it long enough.
    TopPlace const longer = space.find_top(count);
    if (longer.is_empty()) return FreePlace{};
    return 2 * space.count_frames(longer) >= count ? grow_(index, count) : FreePlace{};
}

FreePlace LargeBlocks::grow_(std::uint32_t index, std::uint32_t count) noexcept {
    LargeSpace& space = spaces_[index];
    if (!space.is_started() && !start_space_(index, count)) return FreePlace{};
    TopPlace const found = space.find_top(count);
    if (found.is_empty()) return FreePlace{};
    if (found.end() <= space.open_end() || open_more_(index, found.end())) return space.take_top(found);
    if (!space.end_rooms()) return FreePlace{};
    FreePlace place = space.take(count);
    if (!place.is_empty()) return place;
    TopPlace const shorter = space.find_top(count);
    if (shorter.is_empty() || (shorter.end() > space.open_end() && !open_more_(index, shorter.end())))
        return FreePlace{};
    return space.take_top(shorter);
}

LargeBlocks::RangeAnswer LargeBlocks::open_range_() noexcept {
    std::uint64_t seen = state_.load_acquire();
    if (seen == kOpen) return RangeAnswer::open;
    if (seen == kRefused) return RangeAnswer::refused;
    // The root comes first, because it arms the start of the memory helper (foundation/alloc/HeldMemory.h).
    if (try_ensure_root().is_err() || os::arm_fork_epoch().is_err()) return RangeAnswer::refused;
    std::uint64_t const mark = mark_of_(os::current_fork_epoch());
    // With the mark of its own process, a thread is in the middle of the start.  That thread can be the one that this call
    // interrupted in a signal handler, so the wait has an end.  The mark of another process is the one of a parent, whose
    // thread does not run here, so this thread makes the reservation.
    while (seen == mark || state_.cas_acq_rel(seen, mark).is_err()) {
        seen = wait_for_start_(mark);
        if (seen == kOpen) return RangeAnswer::open;
        if (seen == kRefused) return RangeAnswer::refused;
        if (seen == mark) return RangeAnswer::beside_start;
    }
    // A limit of the data or of all commits counts each open granule, also a free one that lost its frame.  Free blocks would
    // then take the bytes of a longer block, and a span gives its bytes back with its map.  So such a process gets spans.
    if (os::read_process_commit() != os::HostCommit::has_no_limit) {
        close_();
        return RangeAnswer::refused;
    }
    // A fork after the fill left a filled holder.
    if (!reservation_.is_filled()) {
        core::Result<os::Reservation, os::Errno> reserved =
            os::reserve_closed(core::ByteCount{kReservedBytes}, os::ReserveAlignment::huge_page);
        if (reserved.is_err()) {
            close_();
            return RangeAnswer::refused;
        }
        os::Reservation range = std::move(reserved).expect("the test above found a reservation");
        // No fault of a client compacts, and khugepaged collapses no block, as for a span.
        static_cast<void>(range.advise_no_huge(range.whole()));
        static_cast<void>(reservation_.fill(std::move(range)));
    }
    auto const range = reservation_.get();
    first_word_.store_release(range->address_of(range->whole()) ^ kNoReservation);
    os::CpuNodeWay const way = os::pick_cpu_node_way();
    node_way_.store_release(static_cast<std::uint32_t>(way));
    std::uint32_t const node = os::read_cpu_node(way);
    first_node_.store_release(node < kNodesWithSpaces ? node : 0U);
    // The first move needs the look of this function too, so it takes that one.
    moves_left_.store_release(kMostPageMoves - 1);
    // The caller takes from the first space next.
    spaces_[0].touch();
    state_.store_release(kOpen);
    return RangeAnswer::open;
}

std::uint64_t LargeBlocks::wait_for_start_(std::uint64_t mark) const noexcept {
    std::uint64_t seen = mark;
    std::uint32_t looks = 0;
    auto const has_ended = [&state = state_, &seen, &looks, mark]() noexcept {
        seen = state.load_acquire();
        return seen != mark || ++looks == kLooksOfStart;
    };
    os::BackOffTurns backoff = os::BackOffTurns::first();
    os::WaitEngine::back_off_until(os::SpinSite::root_start, backoff, has_ended);
    return seen;
}

void LargeBlocks::let_next_take_look() noexcept {
    std::uint32_t const started = started_.load_acquire();
    for (std::uint32_t first = 0; first != kSpaceCount; first += kSpacesOfNode) {
        // No habit of a space that never started is known, so its takes come to the questions with no mark.
        if ((started >> first & 1U) != 0) spaces_[first].mark_question();
    }
}

void LargeBlocks::ask_before_take_(LargeSpace& space, std::uint32_t count) noexcept {
    process_held_memory.look_at_limit();
    if (GranuleRun const kept = space.take_sample(); !kept.is_empty()) ask_habit_(space, kept);
    if (space.habit(count).is_known()) return;
    GranuleRun const last = space.swap_sample(GranuleRun{kNoGranule, count});
    if (last.first != kNoGranule && space.is_question_due(count)) ask_habit_(space, last);
}

void LargeBlocks::ask_habit_(LargeSpace& space, GranuleRun run) noexcept {
    os::Reservation& range = *reservation_.get();
    space.note_answer(run.count, space.habit(run.count).ask([&range, run](std::uint32_t place) noexcept {
        std::uint64_t const granule = run.first + granule_of_place(place, run.count);
        return range.holds_frame(committed_part(range, granule * kGranuleBytes, kGranuleBytes));
    }));
}

void LargeBlocks::take_frames_behind_(LargeSpace& space, GranuleRun run) noexcept {
    if (!space.try_take_turn(own_mark_())) return;
    space.drain();
    space.take_frames_behind(run);
    space.end_turn();
}

bool LargeBlocks::drop_frames_(LargeSpace& space, GranuleRun run, GranuleRun due) noexcept {
    os::Reservation& range = *reservation_.get();
    // Only a program that fills its blocks now gives the start of a slot back.
    std::uint32_t const moved = due.first == run.first ? move_to_end_(space, due) : 0;
    GranuleRun const rest{due.first + moved, due.count - moved};
    if (rest.is_empty()) return true;
    os::CommittedRange const part =
        committed_part(range, std::uint64_t{rest.first} * kGranuleBytes, std::uint64_t{rest.count} * kGranuleBytes);
    if (range.decommit(part, os::PurgeKind::dont_need).is_err()) {
        // The slot goes on to tell of a frame in each of its granules, so the next owner finds old bytes there.  The moved
        // ones count two times then, until a pass of the purge or the next dying block takes the slot.
        process_held_memory.note_mapped(core::ByteCount{moved * kGranuleBytes});
        return false;
    }
    process_held_memory.note_returned(core::ByteCount{rest.count * kGranuleBytes});
    return true;
}

std::uint32_t LargeBlocks::move_to_end_(LargeSpace& space, GranuleRun due) noexcept {
    if (!can_move_pages()) return 0;
    os::Reservation& range = *reservation_.get();
    // The blocks of the slot were written from their start on, so the pages lie in one run.  Most of these slots had a full
    // block, so the first question is about the last granule, and it is the only one then.
    std::uint32_t count = 0;
    std::uint32_t middle = due.count - 1;
    for (std::uint32_t end = due.count; count < end; middle = count + (end - count) / 2) {
        std::uint64_t const page = std::uint64_t{due.first + middle} * kGranuleBytes;
        if (range.holds_frame(committed_part(range, page, kGranuleBytes))) {
            count = middle + 1;
        } else {
            end = middle;
        }
    }
    std::uint32_t moved = 0;
    for (std::uint32_t part = count; part != 0 && moved < count; moved += part)
        part = move_part_(space, GranuleRun{due.first + moved, count - moved});
    return moved;
}

std::uint32_t LargeBlocks::move_part_(LargeSpace& space, GranuleRun framed) noexcept {
    os::Reservation& range = *reservation_.get();
    auto const fits = [&range, framed](std::uint32_t granules) noexcept {
        return range.lies_in_one_mapping(committed_part(range, std::uint64_t{framed.first} * kGranuleBytes,
                                                        std::uint64_t{granules} * kGranuleBytes));
    };
    std::uint32_t count = framed.count;
    if (count < kFewestGranules) return 0;
    if (!fits(count)) {
        std::uint32_t end = count;
        for (count = 0; end - count > 1;) {
            std::uint32_t const middle = count + (end - count) / 2;
            (fits(middle) ? count : end) = middle;
        }
    }
    TurnMark const own = own_mark_();
    if (count < kFewestGranules || !space.try_take_turn(own)) return 0;
    space.drain();
    TopPlace const found = space.find_end(GranuleRun{framed.first, count});
    bool const is_open = !found.is_empty()
                      && (found.end() <= space.open_end() || open_more_(framed.first / kSpaceGranules, found.end()));
    FreePlace place = is_open ? space.take_top(found) : FreePlace{};
    space.end_turn();
    if (place.is_empty()) return 0;
    // This thread owns the two runs, so the call needs no turn.
    bool const is_moved = move_pages_(GranuleRun{framed.first, count}, GranuleRun{place.first(), count});
    // A handler of this thread can fork during the move.  When another thread had the turn then, the child does not use the
    // space again, and the place stays a block that nobody gives.
    if (!wait_for_turn_(space)) return is_moved ? count : 0;
    if (is_moved) {
        NoOldRuns old{};
        space.give(space.note_frames(std::move(place), old).run);
    } else {
        space.put_back(std::move(place));
    }
    space.end_turn();
    return is_moved ? count : 0;
}

bool LargeBlocks::move_pages_(GranuleRun from, GranuleRun to) noexcept {
    os::Reservation& range = *reservation_.get();
    auto const part = [&range](GranuleRun run) noexcept {
        return committed_part(range, std::uint64_t{run.first} * kGranuleBytes,
                              std::uint64_t{run.count} * kGranuleBytes);
    };
    core::Result<core::Unit, os::Errno> const moved =
        range.move_pages_from(range, part(from), part(to), look_at_host_());
    count_move_(moved);
    return moved.is_ok();
}

void LargeBlocks::count_move_(core::Result<core::Unit, os::Errno> const& moved) noexcept {
    if (moved.err() == core::some(os::Errno::efault)) return;
    static_cast<void>(moves_left_.fetch_sub_acq_rel(moved.is_ok() ? 1 : kMostPageMoves));
}

os::HostCommit LargeBlocks::look_at_host_() const noexcept {
    // The last look found no limit, because a refused move ends all of them.
    bool const is_look = moves_left_.load_acquire() % kMovesOfLook == 0;
    return is_look ? os::read_host_commit() : os::HostCommit::has_no_limit;
}

bool LargeBlocks::start_space_(std::uint32_t index, std::uint32_t count) noexcept {
    LargeSpace& space = spaces_[index];
    GranuleRun const table{index * kSpaceGranules, kTableGranules};
    std::uint32_t const pieces = (count + (kPieceGranules - 1)) / kPieceGranules;
    std::uint32_t const end = table.end() + core::min(pieces * kPieceGranules, kSpaceGranules - kTableGranules);
    if (!open_granules_(index, table.first, end)) return false;
    std::uint64_t const address = first_address_() + std::uint64_t{table.first} * kGranuleBytes;
    space.start(table, SpaceTable{.middle = address + kMiddleBytes});
    space.raise_open_end(end);
    static_cast<void>(started_.fetch_or_acq_rel(1U << index));
    return true;
}

bool LargeBlocks::open_more_(std::uint32_t index, std::uint32_t end) noexcept {
    LargeSpace& space = spaces_[index];
    std::uint32_t const first = space.first();
    std::uint32_t const from = space.open_end();
    std::uint32_t const opened = from - first;
    std::uint32_t const wanted = core::max(end - first, opened + core::max(opened / kGrowthShare, kPieceGranules));
    std::uint32_t const pieces = (wanted + (kPieceGranules - 1)) / kPieceGranules;
    std::uint32_t const to = first + core::min(pieces * kPieceGranules, kSpaceGranules - kTableGranules);
    // A slot asks for its whole room.  The addresses behind it cost nothing, so one call opens the next rooms too.  With a
    // limit that came after the first block the kernel can refuse that, and the call for the one room comes then.
    std::uint32_t const more =
        first + core::min(to - first + kRoomsOfGrowth * (end - space.top()), kSpaceGranules - kTableGranules);
    if (space.has_rooms() && open_granules_(index, from, more)) {
        space.raise_open_end(more);
        return true;
    }
    if (!open_granules_(index, from, to)) return false;
    space.raise_open_end(to);
    return true;
}

bool LargeBlocks::open_granules_(std::uint32_t index, std::uint32_t from, std::uint32_t end) noexcept {
    os::Reservation& range = *reservation_.get();
    os::ReservedRange const part =
        part_of(range, std::uint64_t{from} * kGranuleBytes, std::uint64_t{end - from} * kGranuleBytes);
    // The policy comes first, because the kernel gives the frames of a locked map when it opens.  A refused bind keeps
    // the policy of the thread (the fallbacks of foundation/os/PageSource.h).
    bool const is_even = spaces_[index].count_growths() % 2 == 0;
    os::NodePolicyForm const form = is_even ? os::NodePolicyForm::plain : os::NodePolicyForm::static_nodes;
    for (os::NumaNodeId const node : os::NumaNodeId::check(group_of_(index / kSpacesOfNode)))
        static_cast<void>(range.bind_to_node(part, node, form));
    return range.open_part(part).is_ok();
}

bool LargeBlocks::move_free_pages(os::Reservation& target, os::CommittedRange const& place) noexcept {
    if (!can_move_pages()) return false;
    std::uint32_t const node = os::read_cpu_node(os::CpuNodeWay{node_way_.load_acquire()});
    if (node >= kNodesWithSpaces) return false;
    TurnMark const own = own_mark_();
    std::uint32_t const near = ((1U << kSpacesOfNode) - 1) << group_of_(node) * kSpacesOfNode;
    for (std::uint32_t rest = started_.load_acquire() & near; rest != 0; rest &= rest - 1) {
        LargeSpace& space = spaces_[core::countr_zero(rest)];
        if (!space.try_take_turn(own)) continue;
        space.drain();
        FreePlace free = space.take_framed(granules_of_(place.size()));
        space.end_turn();
        if (free.is_empty()) continue;
        // This thread owns the granules now, so the call needs no turn.
        os::Reservation& range = *reservation_.get();
        os::CommittedRange const from = committed_part(range, free.first() * kGranuleBytes, place.size().raw());
        core::Result<core::Unit, os::Errno> const moved = target.move_pages_from(range, from, place, look_at_host_());
        count_move_(moved);
        // Two mappings hold the granules, so no move takes them.  Their frames go back to the kernel.  So the process does not
        // hold them beside the ones that the chunk gets by page faults, and the next chunk finds another place.
        bool const is_gone =
            moved.is_ok()
            || (moved.err() == core::some(os::Errno::efault) && range.decommit(from, os::PurgeKind::dont_need).is_ok());
        // As in move_to_end_, the child of a fork in a handler can have lost the space.
        if (wait_for_turn_(space)) {
            if (is_gone) {
                space.give_unframed(std::move(free));
            } else {
                space.put_back(std::move(free));
            }
            space.end_turn();
        }
        if (is_gone) process_held_memory.note_returned(place.size());
        return moved.is_ok();
    }
    return false;
}

PurgeStep LargeBlocks::purge_old_() noexcept {
    PurgeStep step{.progress = PurgeProgress::flipped};
    if (!is_open()) return step;
    if (hold_step_() != 0) return_step_(step.census);
    if (purge_space_ < kSpaceCount) step.progress = PurgeProgress::carried;
    return step;
}

void LargeBlocks::flip_() noexcept {
    // A program with no large block writes no page here.
    if (!is_open()) return;
    purge_space_ = 0;
    for (std::uint32_t index = next_started_(0); index < kSpaceCount; index = next_started_(index + 1)) {
        LargeSpace& space = spaces_[index];
        // A busy space goes on with its pass of before.
        if (!take_turn_soon_(space)) continue;
        space.start_pass();
        space.end_turn();
    }
}

std::uint32_t LargeBlocks::next_started_(std::uint32_t from) const noexcept {
    std::uint64_t const rest = std::uint64_t{started_.load_acquire()} >> from << from;
    return rest == 0 ? kSpaceCount : core::wrapping_narrow<std::uint32_t>(core::countr_zero(rest));
}

std::uint32_t LargeBlocks::hold_step_() noexcept {
    std::uint32_t turns = 0;
    while (turns < kTurnsOfPurge) {
        purge_space_ = next_started_(purge_space_);
        if (purge_space_ == kSpaceCount) return 0;
        LargeSpace& space = spaces_[purge_space_];
        // At a limit of the memory, the kernel can stop the thread with the turn, and that thread waits for the memory that
        // the other spaces and the other sources can give.  So a busy space waits for the next period.
        if (!take_turn_soon_(space)) {
            ++purge_space_;
            continue;
        }
        ++turns;
        // A step ends its call before the next one begins, so a call that stands here is the one of a parent process.  The
        // fork can come before the kernel took the frames or after it.  The child cannot tell, so it counts them as there, and
        // a later pass returns them again.
        if (space.runs_in_call().size() != 0) space.end_call([](std::size_t) noexcept { return true; });
        space.drain();
        PassEnd const end = space.step_pass(kLargePurgeGranules);
        space.end_turn();
        std::uint32_t granules = 0;
        for (GranuleRun const& run : space.runs_in_call())
            granules += run.count;
        call_space_ = purge_space_;
        if (end == PassEnd::through) ++purge_space_;
        if (granules != 0) return granules;
    }
    return 0;
}

void LargeBlocks::return_step_(PurgeCensus& census) noexcept {
    LargeSpace& space = spaces_[call_space_];
    os::Reservation& range = *reservation_.get();
    os::DecommitRanges ranges{};
    for (GranuleRun const& run : space.runs_in_call()) {
        static_cast<void>(ranges.append(committed_part(range, run.first * kGranuleBytes, run.count * kGranuleBytes))
                              .expect("one call takes the runs of a step"));
    }
    os::DecommitRangeSet const refused = range.decommit_all(ranges);
    std::size_t rank = 0;
    std::size_t refused_granules = 0;
    std::size_t purged_granules = 0;
    for (GranuleRun const& run : space.runs_in_call()) {
        bool const is_refused = refused.test(core::Index<os::kMaxDecommitRanges>::mask(rank));
        (is_refused ? refused_granules : purged_granules) += run.count;
        ++rank;
    }
    core::ByteCount const returned{purged_granules * kGranuleBytes};
    process_held_memory.note_returned(returned);
    census.returned_bytes = core::ByteCount{census.returned_bytes.raw() + returned.raw()};
    census.purged_granules = core::ElementCount{census.purged_granules.raw() + purged_granules};
    census.refused_granules = core::ElementCount{census.refused_granules.raw() + refused_granules};
    // No take gets a granule of the call before its end, so this step waits for the turn.  The call gave memory back, so a
    // thread that the kernel stopped at a limit goes on.  The child of a fork in a handler can have lost the space, and then
    // no later step uses the call.
    if (!wait_for_turn_(space)) return;
    space.end_call(
        [&refused](std::size_t at) noexcept { return refused.test(core::Index<os::kMaxDecommitRanges>::mask(at)); });
    space.end_turn();
}

LargeSpace::Census LargeBlocks::census() const noexcept {
    LargeSpace::Census sum{};
    for (LargeSpace const& space : spaces_) {
        if (!space.is_started()) continue;
        LargeSpace::Census const one = space.census();
        sum.blocks += one.blocks;
        sum.returned += one.returned;
        sum.holes += one.holes;
        sum.slots += one.slots;
        sum.free_granules += one.free_granules;
        sum.framed_granules += one.framed_granules;
        sum.is_whole = sum.is_whole && one.is_whole;
    }
    return sum;
}

GranuleRun LargeBlocks::run_of_address(AddressWord first) const noexcept {
    if (!holds(first)) return GranuleRun{};
    std::uint64_t const offset = static_cast<std::uint64_t>(first) - first_address_();
    auto const granule = core::wrapping_narrow<std::uint32_t>(offset / kGranuleBytes);
    LargeSpace const& space = spaces_[granule / kSpaceGranules];
    return offset % kGranuleBytes == 0 ? space.block_at(granule) : GranuleRun{};
}

bool LargeBlocks::try_give_address(AddressWord first) noexcept {
    GranuleRun const run = run_of_address(first);
    if (run.is_empty()) return false;
    give_(spaces_[run.first / kSpaceGranules], run, own_mark_(), first, core::ByteCount{run.count * kGranuleBytes});
    return true;
}

void LargeBlocks::refuse_give_(AddressWord first, core::ByteCount bytes) const noexcept {
    if (!run_of_address(first).is_empty()) {
        core::fatal("foundation: a release of {} bytes gave back the block of more than 2 MiB at the address {}, which "
                    "holds another count of granules of 64 KiB, so the count of the release is wrong",
                    bytes.raw(), static_cast<std::uint64_t>(first));
    }
    detail::refuse_block_release_(first, bytes);
}

void detail::refuse_block_release_(AddressWord first, core::ByteCount bytes) noexcept {
    core::fatal("foundation: a release of {} bytes gave the address {} to the allocator, and no block starts there.  "
                "The address or the count of the release is wrong, or the block went back before",
                bytes.raw(), static_cast<std::uint64_t>(first));
}

// Walks the runs from the first one on, and then the lists, the records with no run and the notes.  Each run starts where
// the one before it ends, and the last one ends at the top.  So no two runs share a granule, and each granule has a run.
LargeSpace::Census LargeSpace::census() const noexcept {
    Census sum{};
    std::uint32_t listed = 0;
    // The records of the two ends, and the record none.
    std::uint32_t records = static_cast<std::uint32_t>(RunSlot::first);
    bool is_pass_at_a_run = pass_ == RunSlot::bottom || pass_ == RunSlot::end;
    RunSlot before = RunSlot::bottom;
    std::uint32_t at = run_(before).run.end();
    for (RunSlot slot = run_(before).above; slot != RunSlot::end; slot = run_(slot).above) {
        RunRecord const& own = run_(slot);
        RunState const state = own.state.load_acquire();
        GranuleRun run = own.run;
        bool const is_block = state == RunState::live || state == RunState::returned;
        bool const is_in_slot = is_block && (own.frames & RunFrames::kInSlot) != 0;
        RoomOfBlock const room = is_in_slot ? RoomOfBlock::of(own.before) : RoomOfBlock{};
        if (is_in_slot) run.count = room.count;
        bool const has_place = state != RunState::none && own.below == before && run.first == at && !run.is_empty()
                            && run.count <= top() - at;
        if (!has_place) {
            sum.is_whole = false;
            return sum;
        }
        ++records;
        is_pass_at_a_run = is_pass_at_a_run || slot == pass_;
        if (state == RunState::slot || (own.frames & (RunFrames::kInSlot | RunFrames::kStartsSlot)) != 0) {
            ++(state == RunState::slot ? sum.slots : state == RunState::returned ? sum.returned : sum.blocks);
            sum.framed_granules += own.list + (room.framed == 0 ? 0U : room.framed - own.run.count);
            sum.is_whole =
                sum.is_whole && (room.framed == 0 || (room.framed > own.run.count && room.framed <= room.count));
            before = slot;
            at = run.end();
            continue;
        }
        if (state == RunState::rest) {
            sum.framed_granules += count_frames(run);
            before = slot;
            at = run.end();
            continue;
        }
        if (state == RunState::hole) {
            ++sum.holes;
            sum.free_granules += run.count;
            // Two holes beside each other have one record for the two.
            sum.is_whole = sum.is_whole && run_(before).state.load_acquire() != RunState::hole;
        } else {
            ++(state == RunState::returned ? sum.returned : sum.blocks);
            sum.is_whole = sum.is_whole && run.count >= kFewestGranules && entry_of_(run.first).load_acquire() == slot;
        }
        bool const is_warm = state != RunState::hole || (own.frames & RunFrames::kWarm) != 0;
        bool const is_unused = (own.frames & RunFrames::kUnused) != 0;
        sum.framed_granules += count_run_frames_(slot);
        if ((own.frames & RunFrames::kWritten) == 0) {
            // Only a warm run has no bits.
            sum.is_whole = sum.is_whole && own.frames == RunFrames::kWarm;
        } else {
            each_word_(run, [this, &sum, is_warm, is_unused](std::uint32_t word, std::uint64_t mask) noexcept {
                GranuleWord const& bits = word_at_(word);
                // A granule of a block and of a warm hole has a frame and is not aged.
                if (is_warm) sum.is_whole = sum.is_whole && (bits.framed & ~bits.aged & mask) == mask;
                if (is_unused) sum.is_whole = sum.is_whole && (bits.framed & mask) == 0;
            });
        }
        before = slot;
        at = run.end();
    }
    sum.is_whole = sum.is_whole && at == top() && run_(RunSlot::end).below == before && is_pass_at_a_run;
    for (core::Index<kListCount> const list : core::IndexRange<kListCount>{}) {
        RunSlot last = RunSlot::none;
        for (RunSlot slot = heads_.at(list); slot != RunSlot::none; slot = run_(slot).next.load_acquire()) {
            RunRecord const& hole = run_(slot);
            sum.is_whole = sum.is_whole && hole.state.load_acquire() == RunState::hole && hole.before == last
                        && hole.list == list.raw() && (slot == loose_ || list_of_(hole.run.count) == list.raw());
            last = slot;
            if (++listed > sum.holes) break;
        }
        bool const is_filled = (filled_.at(ListWord::mask(list.raw() / 64)) >> list.raw() % 64 & 1U) != 0;
        // An empty list can keep its bit.
        sum.is_whole = sum.is_whole && (is_filled || heads_.at(list) == RunSlot::none);
    }
    // Each record up to the first unused one has a run or waits for one.
    for (RunSlot slot = freed_; slot != RunSlot::none && records <= static_cast<std::uint32_t>(unused_);
         slot = run_(slot).next.load_acquire()) {
        sum.is_whole = sum.is_whole && run_(slot).state.load_acquire() == RunState::none;
        ++records;
    }
    sum.is_whole = sum.is_whole && records == static_cast<std::uint32_t>(unused_) && listed == sum.holes
                && free_ == sum.free_granules;
    return sum;
}

}  // namespace foundation::alloc
