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

// The bytes of a page of the fill, the most pages of records that a growth keeps ahead of the last full one, the pages
// that one growth fills at most, and the fewest of them while a page is ahead.
constexpr std::uint32_t kFillPageBytes = 4096;
constexpr std::uint32_t kPagesAhead = 16;
constexpr std::uint32_t kPagesOfFill = 6;
constexpr std::uint32_t kFewestPagesOfFill = 4;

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
    if (block != AddressWord{0}) clear_old_(block, bytes, old);
    return block;
}

AddressWord LargeBlocks::take_kept_zeroed(GranuleRun run, core::ByteCount bytes) noexcept {
    OldRuns old{};
    old.add_run(run);
    AddressWord const block = take_kept(run);
    clear_old_(block, bytes, old);
    return block;
}

void LargeBlocks::clear_old_(AddressWord block, core::ByteCount bytes, OldRuns const& old) const noexcept {
    std::uint64_t const end = static_cast<std::uint64_t>(block) + bytes.raw();
    std::uint64_t const base = first_address_.load_acquire();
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

std::uint32_t LargeBlocks::wait_for_space_(std::uint32_t node, TurnMark own) noexcept {
    std::uint32_t const first = node * kSpacesOfNode;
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
        if (2 * space.count_frames(place) >= count) return place;
        space.put_back(std::move(place));
        return FreePlace{};
    }
    // The hole at the end of the space can be too short alone, and a growth makes it long enough.
    TopPlace const longer = space.find_top(count);
    if (longer.is_empty()) return FreePlace{};
    GranuleRun const hole{longer.first(), space.top() - longer.first()};
    return 2 * space.count_frames(hole) >= count ? grow_(index, count) : FreePlace{};
}

FreePlace LargeBlocks::grow_(std::uint32_t index, std::uint32_t count) noexcept {
    LargeSpace& space = spaces_[index];
    if (!space.is_started() && !start_space_(index)) return FreePlace{};
    TopPlace const found = space.find_top(count);
    if (found.is_empty() || (found.end() >= space.open_end() && !open_more_(index, found.end()))) return FreePlace{};
    FreePlace place = space.take_top(found);
    fill_ahead_(index);
    return place;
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
    first_address_.store_release(range->address_of(range->whole()));
    open_bytes_.store_release(kTablesOffset);
    node_way_.store_release(static_cast<std::uint32_t>(os::pick_cpu_node_way()));
    state_.store_release(kOpen);
    return true;
}

bool LargeBlocks::open_part_(std::uint64_t offset, std::uint64_t bytes) noexcept {
    os::Reservation& range = *reservation_.get();
    return range.open_part(part_of(range, offset, bytes)).is_ok();
}

// The next records and the next bits of the space.  The first ones lie around the middle of its table, so one call opens
// them.  Each later part ends where the open pages of the table begin, or begins where they end.
bool LargeBlocks::open_table_(std::uint32_t index) noexcept {
    LargeSpace& space = spaces_[index];
    std::uint32_t const from = space.table_end() - index * kSpaceGranules;
    std::uint64_t const page = table_page_(index);
    std::uint64_t const records = page + kMostHostPageBytes + std::uint64_t{from} * sizeof(GranuleRecord);
    std::uint64_t const bits = page - (std::uint64_t{from} + kTableGranules) / kGranulesOfWord * sizeof(GranuleBits);
    bool const is_open = from == 0 ? open_part_(bits, records + kRecordsOfPart - bits)
                                   : open_part_(records, kRecordsOfPart) && open_part_(bits, kBitsOfPart);
    if (is_open) space.raise_table_end(space.table_end() + kTableGranules);
    return is_open;
}

bool LargeBlocks::start_space_(std::uint32_t index) noexcept {
    LargeSpace& space = spaces_[index];
    std::uint32_t const first = index * kSpaceGranules;
    space.raise_table_end(first);
    if (!open_table_(index)) return false;
    space.start(first, SpaceTable{.middle = first_address_.load_acquire() + table_page_(index) + kFirstBitBytes});
    static_cast<void>(started_.fetch_or_acq_rel(1U << index));
    return true;
}

bool LargeBlocks::open_more_(std::uint32_t index, std::uint32_t end) noexcept {
    LargeSpace& space = spaces_[index];
    std::uint32_t const first = space.first();
    std::uint32_t const from = space.open_end();
    std::uint32_t const opened = from - first;
    // A join reads the record past the last block, so one more granule is open.
    std::uint32_t const needed = end - first + 1;
    std::uint32_t const wanted = core::max(needed, opened + core::max(opened / kGrowthShare, kPieceGranules));
    std::uint32_t const pieces = (wanted + (kPieceGranules - 1)) / kPieceGranules;
    std::uint32_t const to = first + core::min(pieces * kPieceGranules, kSpaceGranules);
    while (to > space.table_end())
        if (!open_table_(index)) return false;
    os::Reservation& range = *reservation_.get();
    std::uint64_t const offset = std::uint64_t{from} * kGranuleBytes;
    std::uint64_t const bytes = std::uint64_t{to - from} * kGranuleBytes;
    // The policy comes first, because the kernel gives the frames of a locked map when it opens.  A refused bind keeps
    // the policy of the thread (the fallbacks of foundation/os/PageSource.h).
    for (os::NumaNodeId const node : os::NumaNodeId::check(index / kSpacesOfNode)) {
        os::NumaNodeSet only_node{};
        only_node.set(node);
        os::Placement const placement =
            space.count_growths() % 2 == 0 ? os::Placement::on_node(node) : os::Placement::interleaved(only_node);
        static_cast<void>(range.bind(part_of(range, offset, bytes), placement));
    }
    if (!open_part_(offset, bytes)) return false;
    space.raise_open_end(to);
    return true;
}

// The frames come in the takes that grow the space, some pages for each growth, so each growth pays about the same.  The
// pages ahead are at most as many as the full ones.  So a space of less than 12 MiB, whose records fill no page, gets no
// page ahead.  A refused call leaves the records to their first write.
// A look with nothing to fill notes where the next full page ends, and the growths before that place need no look.
void LargeBlocks::fill_ahead_(std::uint32_t index) noexcept {
    LargeSpace& space = spaces_[index];
    std::uint32_t const used = space.top() - space.first();
    if (os::host_page_bytes().raw() != kFillPageBytes) {
        space.note_next_fill(~std::uint32_t{0});
        return;
    }
    std::uint32_t const full = (used * std::uint32_t{sizeof(GranuleRecord)} + kFirstBitBytes) / kFillPageBytes;
    std::uint32_t const filled = space.filled_pages();
    std::uint32_t const to = core::min(full + core::min(full, kPagesAhead), filled + kPagesOfFill);
    bool const has_page_ahead = filled > full;
    if (to <= filled || (has_page_ahead && to - filled < kFewestPagesOfFill)) {
        std::uint32_t const next_used =
            ((full + 1) * kFillPageBytes - kFirstBitBytes) / std::uint32_t{sizeof(GranuleRecord)};
        space.note_next_fill(space.first() + next_used);
        return;
    }
    os::Reservation& range = *reservation_.get();
    static_cast<void>(range.populate(committed_part(range, table_page_(index) + std::uint64_t{filled} * kFillPageBytes,
                                                    std::uint64_t{to - filled} * kFillPageBytes)));
    space.raise_filled_pages(to);
}

bool LargeBlocks::move_free_pages(os::Reservation& target, os::CommittedRange const& place) noexcept {
    if (!can_move_pages()) return false;
    std::uint32_t const node = os::read_cpu_node(os::CpuNodeWay{node_way_.load_acquire()});
    if (node >= kNodesWithSpaces) return false;
    TurnMark const own = own_mark_();
    std::uint32_t const group = ((1U << kSpacesOfNode) - 1) << node * kSpacesOfNode;
    for (std::uint32_t rest = started_.load_acquire() & group; rest != 0; rest &= rest - 1) {
        LargeSpace& space = spaces_[core::countr_zero(rest)];
        if (!space.try_take_turn(own)) continue;
        space.drain();
        FreePlace free = space.take_framed(granules_of_(place.size()));
        space.end_turn();
        if (free.is_empty()) continue;
        // This thread owns the granules now, so the call needs no turn.
        os::Reservation& range = *reservation_.get();
        os::CommittedRange const from = committed_part(range, free.first() * kGranuleBytes, place.size().raw());
        bool const is_moved = target.move_pages_from(range, from, place).is_ok();
        bool const has_turn = wait_for_turn_(space, own);
        CRUCIBLE_FATAL_INVARIANT(has_turn);
        if (is_moved) {
            space.give_unframed(std::move(free));
        } else {
            space.put_back(std::move(free));
        }
        space.end_turn();
        if (is_moved) process_held_memory.note_returned(place.size());
        static_cast<void>(page_moves_.fetch_add_acq_rel(is_moved ? 1U : kMostPageMoves));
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
    for (LargeSpace& space : spaces_) {
        if (!space.is_started() || !wait_for_turn_(space, own)) continue;
        space.start_pass();
        space.end_turn();
    }
}

std::uint32_t LargeBlocks::hold_step_() noexcept {
    TurnMark const own = own_mark_();
    std::uint32_t turns = 0;
    while (turns < kTurnsOfPurge && purge_space_ < kSpaceCount) {
        LargeSpace& space = spaces_[purge_space_];
        if (!space.is_started() || !wait_for_turn_(space, own)) {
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
        sum.kept += one.kept;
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
    std::uint64_t const offset = static_cast<std::uint64_t>(first) - first_address_.load_acquire();
    auto const granule = core::wrapping_narrow<std::uint32_t>(offset / kGranuleBytes);
    LargeSpace const& space = spaces_[granule / kSpaceGranules];
    if (offset % kGranuleBytes != 0 || granule >= space.top()) return GranuleRun{};
    return space.block_at(granule);
}

bool LargeBlocks::try_give_address(AddressWord first) noexcept {
    GranuleRun const run = run_of_address(first);
    if (run.is_empty()) return false;
    give(run);
    return true;
}

void LargeBlocks::refuse_give_(AddressWord first, core::ByteCount bytes) const noexcept {
    if (!run_of_address(first).is_empty()) {
        core::fatal(
            "foundation: a release of {} bytes gave back the block of more than 128 KiB at the address {}, which "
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

// Walks the runs from the first one on, and then the lists.  Each run starts where the one before it ends, and the last
// one ends at the top.  So no two runs share a granule, and each granule has a run.
LargeSpace::Census LargeSpace::census() const noexcept {
    // The granules inside of a run whose records the census reads.
    constexpr std::uint32_t kLooksInside = 256;
    Census sum{};
    // No block ever had the granule at the top, because the top only grows.
    sum.is_whole = record_(top()).state.load_acquire() == 0;
    std::uint32_t listed = 0;
    bool is_pass_at_a_start = pass_start_ == top();
    for (std::uint32_t at = first_ + 1; at != top();) {
        is_pass_at_a_start = is_pass_at_a_start || at == pass_start_;
        GranuleRecord const& own = record_(at);
        std::uint32_t const state = own.state.load_acquire();
        GranuleRun const run{at, own.count};
        // A block on the stack and a kept one changed only their first record.
        bool const has_live_tail = (state == kReturned || state == kKept) && run.count > 1;
        std::uint32_t const last = has_live_tail ? kLive : state;
        bool const has_end = !run.is_empty() && run.count <= top() - at && record_(run.end() - 1).count == run.count
                          && state_of_(run.end() - 1) == last;
        if (!has_end) {
            sum.is_whole = false;
            return sum;
        }
        if (state == kHole) {
            ++sum.holes;
            sum.free_granules += run.count;
            // Two holes beside each other have one hole for the two.
            sum.is_whole = sum.is_whole && state_of_(at - 1) != kHole;
        } else {
            ++(state == kKept ? sum.kept : state == kReturned ? sum.returned : sum.blocks);
        }
        // A record inside of a run is no start, so the way from a noted place ends at a run (find_start_).
        for (std::uint32_t inside = at + 1; inside < core::min(run.end(), at + kLooksInside); ++inside) {
            std::uint32_t const old = record_(inside).state.load_acquire();
            sum.is_whole = sum.is_whole && (old == 0 || (old & (kTail | kInner)) != 0);
        }
        each_word_(run, [this, &sum, state](std::uint32_t word, std::uint64_t mask) noexcept {
            GranuleBits const& bits = bits_at_(word);
            sum.framed_granules += core::wrapping_narrow<std::uint32_t>(core::popcount(bits.framed & mask));
            // A granule of a block has a frame and is not aged.
            if (state != kHole) sum.is_whole = sum.is_whole && (bits.framed & ~bits.aged & mask) == mask;
        });
        at = run.end();
    }
    for (core::Index<kListCount> const list : core::IndexRange<kListCount>{}) {
        std::uint32_t before = kNoGranule;
        for (std::uint32_t at = heads_.at(list); at != kNoGranule; at = record_(at).next.load_acquire()) {
            sum.is_whole = sum.is_whole && state_of_(at) == kHole && record_(at).before == before
                        && list_of_(record_(at).count) == list.raw();
            before = at;
            if (++listed > sum.holes) break;
        }
        bool const is_filled = (filled_.at(ListWord::mask(list.raw() / 64)) >> list.raw() % 64 & 1U) != 0;
        sum.is_whole = sum.is_whole && is_filled == (heads_.at(list) != kNoGranule);
    }
    sum.is_whole = sum.is_whole && is_pass_at_a_start && listed == sum.holes && free_ == sum.free_granules;
    return sum;
}

}  // namespace foundation::alloc
