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
AddressWord LargeBlocks::take_zeroed(core::ByteCount bytes) noexcept {
    OldRuns old{};
    AddressWord const block = take_<OldRuns&>(bytes, old);
    if (block == AddressWord{0}) return block;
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
    if (count <= written) return false;
    os::Reservation& range = *reservation_.get();
    std::uint64_t const offset = static_cast<std::uint64_t>(block) - first_address_();
    os::CommittedRange const rest =
        committed_part(range, offset + written * kGranuleBytes, std::uint64_t{count - written} * kGranuleBytes);
    if (range.decommit(rest, os::PurgeKind::dont_need).is_err()) return false;
    OldRuns front{};
    front.add_run(GranuleRun{core::wrapping_narrow<std::uint32_t>(offset / kGranuleBytes), written});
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

std::uint32_t LargeBlocks::wait_for_space_(std::uint32_t group, TurnMark own) noexcept {
    std::uint32_t const first = group * kSpacesOfNode;
    os::BackOffTurns backoff = os::BackOffTurns::first();
    for (;;) {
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

bool LargeBlocks::wait_for_turn_(LargeSpace& space, TurnMark own) noexcept {
    os::BackOffTurns backoff = os::BackOffTurns::first();
    while (!space.try_take_turn(own)) {
        if (space.has_lost_turn(own)) return false;
        auto const is_free = [&space]() noexcept { return space.has_free_turn(); };
        os::WaitEngine::back_off_until(os::SpinSite::root_start, backoff, is_free);
    }
    return true;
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
    if (found.is_empty() || (found.end() > space.open_end() && !open_more_(index, found.end()))) return FreePlace{};
    return space.take_top(found);
}

bool LargeBlocks::open_range_() noexcept {
    std::uint64_t seen = state_.load_acquire();
    if (seen == kOpen) return true;
    if (seen == kRefused) return false;
    // The root comes first, because it arms the start of the memory helper (foundation/alloc/HeldMemory.h).
    if (try_ensure_root().is_err() || os::arm_fork_epoch().is_err()) return false;
    std::uint64_t const mark = mark_of_(os::current_fork_epoch());
    // A thread that finds the mark of its own process waits for the reservation, as for the start of the root.  The mark
    // of another process is the one of a parent, whose thread does not run here, so this thread makes the reservation.
    while (seen == mark || state_.cas_acq_rel(seen, mark).is_err()) {
        auto const is_settled = [&word = state_, &seen, mark]() noexcept {
            seen = word.load_acquire();
            return seen != mark;
        };
        os::BackOffTurns backoff = os::BackOffTurns::first();
        os::WaitEngine::back_off_until(os::SpinSite::root_start, backoff, is_settled);
        if (seen == kOpen) return true;
        if (seen == kRefused) return false;
    }
    // A fork after the fill left a filled holder.
    if (!reservation_.is_filled()) {
        core::Result<os::Reservation, os::Errno> reserved =
            os::reserve_closed(core::ByteCount{kReservedBytes}, os::ReserveAlignment::huge_page);
        if (reserved.is_err()) {
            close_();
            return false;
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
    moves_left_.store_release(kMostPageMoves);
    // The caller takes from the first space next.
    spaces_[0].touch();
    state_.store_release(kOpen);
    return true;
}

void LargeBlocks::ask_about_last_(LargeSpace& space, std::uint32_t count) noexcept {
    GranuleRun const last = space.swap_sample(GranuleRun{kNoGranule, count});
    if (last.first != kNoGranule) ask_habit_(space, last);
}

void LargeBlocks::ask_habit_(LargeSpace& space, GranuleRun run) noexcept {
    os::Reservation& range = *reservation_.get();
    // The places of a block that a question can be about, from its second granule up to three quarters.
    auto const is_written = [&range, run](std::uint32_t place) noexcept {
        std::uint32_t const count = run.count;
        // Programs write round parts such as a half, so the question stands an eighth of the part behind it.
        std::uint32_t const part = place == 5 ? count - count / 4 : count >> (5 - place);
        std::uint32_t const granule = place == 0 ? 1 : part + part / 8;
        return range.holds_frame(committed_part(range, (run.first + granule) * kGranuleBytes, 4096));
    };
    auto const search = [&is_written]() noexcept {
        std::uint32_t low = 0;
        for (std::uint32_t high = LargeSpace::kEmptiest; low < high;) {
            std::uint32_t const middle = (low + high) / 2;
            if (is_written(middle))
                low = middle + 1;
            else
                high = middle;
        }
        return LargeSpace::kEmptiest - low;
    };
    std::uint32_t const habit = space.habit(run.count);
    std::uint32_t const empty = habit & LargeSpace::kEmptyBits;
    std::uint32_t const written = LargeSpace::kEmptiest - empty;
    std::uint32_t const answers = habit / LargeSpace::kOneAnswer % (LargeSpace::kMostAnswers + 1);
    auto const keep = [&space, run](std::uint32_t emptiness, std::uint32_t count, std::uint32_t marks,
                                    std::uint32_t wait) noexcept {
        space.set_habit(run.count, emptiness | count * LargeSpace::kOneAnswer | marks, wait);
    };
    // Each answer that agrees doubles the wait.
    std::uint32_t const longer = core::min(empty == 0 ? LargeSpace::kMostWaitOfFull : LargeSpace::kMostWait,
                                           2 * (habit / LargeSpace::kOneWait) + 7);
    // The first answers: the fullest block of them gives the habit.
    if ((habit & LargeSpace::kIsKnown) == 0) {
        std::uint32_t const seen = search();
        std::uint32_t const fullest = answers == 0 ? seen : core::min(empty, seen);
        // No block is fuller than a full one, so that answer is the last one.
        if (fullest == 0) return keep(0, 0, LargeSpace::kIsKnown, LargeSpace::kMostWait);
        bool const is_last = answers + 1 == LargeSpace::kFirstAnswers;
        return keep(fullest, is_last ? 0 : answers + 1, is_last ? LargeSpace::kIsKnown : 0U, 0);
    }
    // A fuller block changes the habit at once.  An emptier one only does with a run of kMostAnswers such answers, because
    // the frames of full blocks in slots cost much more than the page faults of empty blocks at exact places.
    bool const asks_below =
        written == LargeSpace::kEmptiest || answers != 0 || (written != 0 && (habit & LargeSpace::kAskedBelow) == 0);
    std::uint32_t const marks = LargeSpace::kIsKnown | (asks_below ? LargeSpace::kAskedBelow : 0U);
    if (!asks_below) {
        if (is_written(written)) {
            space.ask_each_octave();
            return keep(search(), 0, marks, 7);
        }
        return keep(empty, 0, marks, longer);
    }
    if (is_written(written - 1)) return keep(empty, 0, marks, longer);
    if (answers + 1 < LargeSpace::kMostAnswers) return keep(empty, answers + 1, marks, 3);
    keep(search(), 0, marks, 7);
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
    // limit of all commits the kernel can refuse that, and the call for the one room comes then.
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
    for (os::NumaNodeId const node : os::NumaNodeId::check(group_of_(index / kSpacesOfNode))) {
        os::NumaNodeSet only_node{};
        only_node.set(node);
        os::Placement const placement = spaces_[index].count_growths() % 2 == 0 ? os::Placement::on_node(node)
                                                                                : os::Placement::interleaved(only_node);
        static_cast<void>(range.bind(part, placement));
    }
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
        // The last look found no limit, because a refused move ends all of them.
        bool const is_look = moves_left_.load_acquire() % kMovesOfLook == 0;
        os::HostCommit const host = is_look ? os::read_host_commit() : os::HostCommit::has_no_limit;
        bool const is_moved = target.move_pages_from(range, from, place, host).is_ok();
        bool const has_turn = wait_for_turn_(space, own);
        CRUCIBLE_FATAL_INVARIANT(has_turn);
        if (is_moved) {
            space.give_unframed(std::move(free));
        } else {
            space.put_back(std::move(free));
        }
        space.end_turn();
        if (is_moved) process_held_memory.note_returned(place.size());
        static_cast<void>(moves_left_.fetch_sub_acq_rel(is_moved ? 1 : kMostPageMoves));
        return is_moved;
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
    purge_space_ = 0;
    if (!is_open()) return;
    TurnMark const own = own_mark_();
    for (std::uint32_t index = next_started_(0); index < kSpaceCount; index = next_started_(index + 1)) {
        LargeSpace& space = spaces_[index];
        if (!wait_for_turn_(space, own)) continue;
        space.start_pass();
        space.end_turn();
    }
}

std::uint32_t LargeBlocks::next_started_(std::uint32_t from) const noexcept {
    std::uint64_t const rest = std::uint64_t{started_.load_acquire()} >> from << from;
    return rest == 0 ? kSpaceCount : core::wrapping_narrow<std::uint32_t>(core::countr_zero(rest));
}

std::uint32_t LargeBlocks::hold_step_() noexcept {
    TurnMark const own = own_mark_();
    std::uint32_t turns = 0;
    while (turns < kTurnsOfPurge) {
        purge_space_ = next_started_(purge_space_);
        if (purge_space_ == kSpaceCount) return 0;
        LargeSpace& space = spaces_[purge_space_];
        if (!wait_for_turn_(space, own)) {
            ++purge_space_;
            continue;
        }
        ++turns;
        // One thread purges, so a call that stands here is the one of a parent process.  The kernel did not take the
        // frames of the child.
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
    process_held_memory.note_returned(core::ByteCount{purged_granules * kGranuleBytes});
    census.purged_granules = core::ElementCount{census.purged_granules.raw() + purged_granules};
    census.refused_granules = core::ElementCount{census.refused_granules.raw() + refused_granules};
    bool const has_turn = wait_for_turn_(space, own_mark_());
    CRUCIBLE_FATAL_INVARIANT(has_turn);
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
        if (is_block && own.before != RunSlot::none) run.count = static_cast<std::uint32_t>(own.before);
        bool const has_place = state != RunState::none && own.below == before && run.first == at && !run.is_empty()
                            && run.count <= top() - at;
        if (!has_place) {
            sum.is_whole = false;
            return sum;
        }
        ++records;
        is_pass_at_a_run = is_pass_at_a_run || slot == pass_;
        if (state == RunState::slot || (own.frames & RunFrames::kInSlot) != 0) {
            ++(state == RunState::slot ? sum.slots : state == RunState::returned ? sum.returned : sum.blocks);
            sum.framed_granules += own.list;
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
