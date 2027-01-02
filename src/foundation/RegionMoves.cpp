// The fit of the next region in the block of the old one, and the order of the moves of its
// ranges (foundation/RegionMoves.h).

#include <foundation/RegionMoves.h>

#include <foundation/alloc/Layout.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/Sort.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::detail {

CountFit judge_counts_(core::Side<core::side::HeldStorage, core::ByteCount> held,
                       core::Side<core::side::AskedStorage, core::ByteCount> asked) noexcept {
    core::ByteCount const held_bytes = held.value();
    core::ByteCount const asked_bytes = asked.value();
    if (asked_bytes.raw() > held_bytes.raw()) return CountFit::misfits;
    core::Option<alloc::SizeClass> const held_class = alloc::class_of_rounded_bytes(held_bytes);
    if (held_class.is_some()) {
        return held_class == alloc::class_of_rounded_bytes(asked_bytes) ? CountFit::fits : CountFit::misfits;
    }
    // The block is a span, and only a region of the same count of units takes it.
    if (alloc::class_of_rounded_bytes(asked_bytes).is_some()) return CountFit::misfits;
    auto const units_of = [](core::ByteCount bytes) noexcept {
        return (bytes.raw() - 1) / core::kHugePageBytes.raw() + 1;
    };
    return units_of(held_bytes) == units_of(asked_bytes) ? CountFit::fits_on_near_node : CountFit::misfits;
}

namespace {

// ── The places of the moves ────────────────────────────────────────────────

// The bytes of one move on one side: the offset of the first one, and the offset past the
// last one.  move is the position of the move in its list.
struct Place {
    std::size_t first = 0;
    std::size_t end = 0;
    std::size_t move = 0;
};

enum class PlaceSide : std::uint8_t {
    source,
    target
};

// The end of a range that wraps is the largest offset, so no region holds such a range.
[[nodiscard]] Place place_of(ByteMove const& move, std::size_t position, PlaceSide side) noexcept {
    std::size_t const first = side == PlaceSide::source ? move.source().start().raw() : move.target().raw();
    return Place{.first = first, .end = core::saturating_add(first, move.source().length().raw()), .move = position};
}

// The places of one side of the moves, in the order of their first bytes.  A move of no byte
// has no place.  Complexity: O(moves log moves).
[[nodiscard]] core::HeapArray<Place> sort_places(core::Alloc alloc, core::View<ByteMove const> moves,
                                                 PlaceSide side) noexcept {
    std::size_t count = 0;
    for (ByteMove const& move : moves) {
        if (move.source().length().raw() != 0) ++count;
    }
    core::HeapArray<Place> places = core::mint_heap_array_written<Place>(
        alloc, core::HeapCount<Place>::expect_fits(count, "a list of moves fits in memory"),
        [moves, side](auto& lease) noexcept {
            std::size_t position = 0;
            for (ByteMove const& move : moves) {
                if (move.source().length().raw() != 0) lease.put(place_of(move, position, side));
                ++position;
            }
        });
    core::HeapArray<Place> room = core::mint_heap_array(alloc, core::HeapCount<Place>::of(places), Place{});
    return core::with_mut(std::move(places), [&room](auto elements) noexcept {
        room = core::with_mut(std::move(room), [&elements](auto scratch) noexcept {
            core::sort_stably(std::move(elements), std::move(scratch),
                              core::order_by_key([](Place const& place) noexcept { return place.first; }))
                .expect("a sort by an integer key with a scratch of the same count");
        });
    });
}

// True when no two places share a byte, and each one ends inside the region.
[[nodiscard]] bool stand_apart_inside(core::View<Place const> places, core::ByteCount region) noexcept {
    std::size_t before = 0;
    for (Place const& place : places) {
        if (place.first < before) return false;
        before = place.end;
    }
    return before <= region.raw();
}

// ── The order of the moves ─────────────────────────────────────────────────

// What one step of the order does with the range of its move.
enum class StepKind : std::size_t {
    direct,  // from its source to its target
    into_room,  // from its source into the waiting room
    out_of_room,  // from the waiting room to its target
};

struct Step {
    std::size_t move = 0;
    // The first byte of the range in the waiting room, for the two kinds of the room.
    std::size_t place_in_room = 0;
    StepKind kind = StepKind::direct;
};

// The mark past the last pair of a list of pairs.
constexpr std::size_t kNoPair = ~std::size_t{0};

// A source and a target that share a byte and belong to two moves: the move of the target waits
// for the move of the source.  Each pair stands in two lists, one of its source and one of its
// target.
struct SharedPair {
    std::size_t source_move = 0;
    std::size_t target_move = 0;
    std::size_t next_of_source = kNoPair;
    std::size_t next_of_target = kNoPair;
};

// What the order knows of one move.
struct MoveState {
    // The count of the other ranges that still stand in the target of the move.
    std::size_t waits = 0;
    // The pairs of its source, which name the moves that wait for it, and of its target.
    std::size_t first_of_source = kNoPair;
    std::size_t first_of_target = kNoPair;
    std::size_t place_in_room = 0;
    // The last walk that came to the move (find_shortest_of_cycle_).
    std::size_t walk = 0;
    bool has_left_source = false;
    bool is_in_room = false;
    [[maybe_unused]] core::FixedArray<std::uint8_t, 6> pad{};
};

// The steps that bring each range to its target.
//
// A move waits for each other move whose range stands in its target.  A move with no wait goes
// into the queue.  A range that leaves its source ends one wait of each move that waits for it.
// When the queue is empty and some moves wait, each of them waits for a range that did not leave
// its source, so a walk from a move to one that it waits for comes back to a move of its own.
// That is a cycle.  Its shortest range goes into the waiting room, so its source is free, and the
// queue fills again.
//
// No two sources share a byte, and neither do two targets.  So the pairs are fewer than the
// sources and the targets together.
class MoveOrder final {
    core::View<ByteMove const> moves_;
    core::HeapArray<MoveState, core::WithHolder> states_;
    core::HeapArray<SharedPair, core::WithHolder> pairs_;
    // The moves with no wait, in the order in which their last wait ended.
    core::HeapArray<std::size_t, core::WithHolder> queue_;
    core::HeapArray<Step, core::WithHolder> steps_;
    std::size_t queued_ = 0;
    std::size_t step_count_ = 0;
    std::size_t walks_ = 0;
    // The bytes of the room that hold a range or stood before one, the ranges in it, and the
    // most bytes that it held.
    std::size_t room_end_ = 0;
    std::size_t ranges_in_room_ = 0;
    std::size_t room_bytes_ = 0;

    template <class Element>
    [[nodiscard]] static core::HeapArray<Element> mint_list_(core::Alloc alloc, std::size_t count,
                                                             Element const& value) noexcept {
        return core::mint_heap_array(
            alloc, core::HeapCount<Element>::expect_fits(count, "a list of moves fits in memory"), value);
    }

    template <class Element>
    [[nodiscard]] static Element read_(core::HeapArray<Element, core::WithHolder> const& list,
                                       std::size_t position) noexcept {
        return *list.get(position).expect("a position of the order is below the count of its list");
    }

    [[nodiscard]] std::size_t length_of_(std::size_t move) const noexcept {
        return (*moves_.get(move).expect("a move is a position of the list")).source().length().raw();
    }

    // Finds each pair of a source and a target that share a byte, in one pass over the two
    // sorted lists: the place that ends first shares no byte with a later place of the other
    // side.  Complexity: O(places).
    void find_pairs_(core::View<Place const> sources, core::View<Place const> targets) noexcept {
        std::size_t source_position = 0;
        std::size_t target_position = 0;
        std::size_t pair = 0;
        while (source_position < sources.size() && target_position < targets.size()) {
            Place const source = *sources.get(source_position).expect("the loop keeps the position below the count");
            Place const target = *targets.get(target_position).expect("the loop keeps the position below the count");
            if (source.first < target.end && target.first < source.end && source.move != target.move) {
                MoveState leaver = read_(states_, source.move);
                MoveState waiter = read_(states_, target.move);
                pairs_.set(pair, SharedPair{.source_move = source.move,
                                            .target_move = target.move,
                                            .next_of_source = leaver.first_of_source,
                                            .next_of_target = waiter.first_of_target});
                leaver.first_of_source = pair;
                waiter.first_of_target = pair;
                ++waiter.waits;
                states_.set(source.move, leaver);
                states_.set(target.move, waiter);
                ++pair;
            }
            if (source.end <= target.end) ++source_position;
            if (target.end <= source.end) ++target_position;
        }
    }

    void put_step_(Step step) noexcept { steps_.set(step_count_++, step); }

    // The range of the move leaves its source, and each move that waited for it alone goes into
    // the queue.
    void leave_source_(std::size_t move) noexcept {
        states_.update(move, [](MoveState& state) noexcept { state.has_left_source = true; });
        for (std::size_t at = read_(states_, move).first_of_source; at != kNoPair;) {
            SharedPair const pair = read_(pairs_, at);
            std::size_t const left =
                states_.update(pair.target_move, [](MoveState& state) noexcept { return --state.waits; });
            if (left == 0) queue_.set(queued_++, pair.target_move);
            at = pair.next_of_source;
        }
    }

    // A move whose range stands in the target of the waiting move.
    [[nodiscard]] std::size_t blocker_of_(std::size_t move) const noexcept {
        for (std::size_t at = read_(states_, move).first_of_target; at != kNoPair;) {
            SharedPair const pair = read_(pairs_, at);
            if (!read_(states_, pair.source_move).has_left_source) return pair.source_move;
            at = pair.next_of_target;
        }
        core::fatal("a move of a region waits, and no range stands in its target");
    }

    // The shortest range of a cycle that the waiting move leads to, and the first one in the
    // list for two of one length.  Complexity: O(moves).
    [[nodiscard]] std::size_t find_shortest_of_cycle_(std::size_t move) noexcept {
        ++walks_;
        while (read_(states_, move).walk != walks_) {
            states_.update(move, [walk = walks_](MoveState& state) noexcept { state.walk = walk; });
            move = blocker_of_(move);
        }
        std::size_t shortest = move;
        for (std::size_t other = blocker_of_(move); other != move; other = blocker_of_(other)) {
            bool const is_shorter = length_of_(other) < length_of_(shortest)
                                 || (length_of_(other) == length_of_(shortest) && other < shortest);
            if (is_shorter) shortest = other;
        }
        return shortest;
    }

    // The range of the move goes into the room, past each range that waits there.
    void enter_room_(std::size_t move) noexcept {
        std::size_t const place = room_end_;
        room_end_ += length_of_(move);
        room_bytes_ = core::max(room_bytes_, room_end_);
        ++ranges_in_room_;
        states_.update(move, [place](MoveState& state) noexcept {
            state.is_in_room = true;
            state.place_in_room = place;
        });
        put_step_(Step{.move = move, .place_in_room = place, .kind = StepKind::into_room});
        leave_source_(move);
    }

    // The target of the queued move is free, so its range goes there.  An empty room starts
    // again at its first byte.
    void settle_(std::size_t move) noexcept {
        MoveState const state = read_(states_, move);
        if (!state.is_in_room) {
            put_step_(Step{.move = move, .place_in_room = 0, .kind = StepKind::direct});
            leave_source_(move);
            return;
        }
        put_step_(Step{.move = move, .place_in_room = state.place_in_room, .kind = StepKind::out_of_room});
        if (--ranges_in_room_ == 0) room_end_ = 0;
    }

public:
    // The order of the moves with a place on each side.  The places of each side are sorted and
    // stand apart.  Complexity: O(moves), and O(moves) more for each range that goes into the room.
    MoveOrder(core::Alloc alloc, core::View<ByteMove const> moves, core::View<Place const> sources,
              core::View<Place const> targets) noexcept
        : moves_{moves},
          states_{mint_list_(alloc, moves.size(), MoveState{})},
          pairs_{mint_list_(alloc, sources.size() + targets.size(), SharedPair{})},
          queue_{mint_list_(alloc, targets.size(), std::size_t{0})},
          steps_{mint_list_(alloc, 2 * targets.size(), Step{})} {
        find_pairs_(sources, targets);
        for (Place const& target : targets) {
            if (read_(states_, target.move).waits == 0) queue_.set(queued_++, target.move);
        }
        std::size_t settled = 0;
        for (Place const& target : targets) {
            while (true) {
                for (; settled < queued_; ++settled)
                    settle_(read_(queue_, settled));
                if (read_(states_, target.move).waits == 0) break;
                enter_room_(find_shortest_of_cycle_(target.move));
            }
        }
        CRUCIBLE_FATAL_INVARIANT(queued_ == targets.size());
    }

    // The steps in their order.
    [[nodiscard]] core::View<Step const> steps() const& noexcept {
        return steps_.view().window(0, step_count_).expect("each move has at most two steps");
    }
    // The bytes of the waiting room, or zero for moves with no cycle.
    [[nodiscard]] std::size_t room_bytes() const noexcept { return room_bytes_; }
};

// ── The bytes ──────────────────────────────────────────────────────────────

// The bytes of a range from its first one on.  Each place ends inside its region, and the block
// holds the two regions.
[[nodiscard]] core::View<std::uint8_t> range_of(core::View<std::uint8_t> bytes, std::size_t first,
                                                std::size_t length) noexcept {
    return bytes.window(first, length).expect("a range of a move is inside of its bytes");
}

// Copies a range to a run of the same length, which can share bytes with it.
void copy_range(core::View<std::uint8_t> target, core::View<std::uint8_t const> source) noexcept {
    core::copy(target, source).expect("the two runs of a move hold one count of bytes");
}

// The waiting room of the count, or no value when the host refuses it.  A count of zero gives a
// block of no byte.
[[nodiscard]] core::Option<AnyAlignedBytes<64>> try_mint_room(core::Alloc alloc, std::size_t bytes) noexcept {
    if (bytes == 0) return core::some(AnyAlignedBytes<64>{});
    auto const count = alloc::BlockBytes<64>::check(bytes).expect("the ranges of a region take no more bytes than it");
    return try_mint_aligned_bytes_zeroed(alloc, count).ok().map([](AlignedBytes<64> room) noexcept {
        return AnyAlignedBytes<64>{std::move(room)};
    });
}

}  // namespace

bool move_ranges_(core::Alloc alloc, core::View<std::uint8_t> block, core::View<ByteMove const> moves,
                  core::Side<core::side::EndedRegion, core::ByteCount> ended,
                  core::Side<core::side::NextRegion, core::ByteCount> next) noexcept {
    core::HeapArray<Place> const sources = sort_places(alloc, moves, PlaceSide::source);
    core::HeapArray<Place> const targets = sort_places(alloc, moves, PlaceSide::target);
    if (!stand_apart_inside(sources.view(), ended.value()) || !stand_apart_inside(targets.view(), next.value()))
        return false;
    MoveOrder const order{alloc, moves, sources.view(), targets.view()};
    CRUCIBLE_LET_ELSE(room, try_mint_room(alloc, order.room_bytes()), false);

    // No step writes over a byte that a later step reads:
    //   1. A step writes the target of its move, or its place in the room, and no other byte.
    //   2. A range leaves its source in its direct step or in its step into the room.  Each
    //      other range that stood in the target of a move left its source before the step that
    //      writes this target, because that step comes only when the move has no wait.
    //   3. So the bytes of a source change only after its range left, or in its own direct step
    //      when its target shares bytes with it.  The copy takes two runs that share bytes, and
    //      it gives the target the bytes that the source had before the call.
    //   4. A range in the room keeps its bytes until its step out of it.  The next range goes
    //      past each range that waits there, and the room starts again at its first byte only
    //      when no range waits in it.
    //   5. A range at its target stays as it is, because no two targets share a byte.
    // So each step reads the bytes that the old region wrote.
    for (Step const& step : order.steps()) {
        ByteMove const& move = *moves.get(step.move).expect("a step names a position of the list");
        std::size_t const length = move.source().length().raw();
        std::size_t const from = move.source().start().raw();
        std::size_t const to = move.target().raw();
        switch (step.kind) {
            case StepKind::direct:
                if (from != to) copy_range(range_of(block, to, length), range_of(block, from, length));
                break;
            case StepKind::into_room:
                copy_range(range_of(room.view(), step.place_in_room, length), range_of(block, from, length));
                break;
            case StepKind::out_of_room:
                copy_range(range_of(block, to, length), range_of(room.view(), step.place_in_room, length));
                break;
            default:
                core::unreachable();
        }
    }

    // Each byte between two targets can hold a byte of the old region, up to the end of the
    // shorter region.  The block reads zero past the old region, and no source stands there.
    std::size_t const shared = core::min(ended.value().raw(), next.value().raw());
    std::size_t cleared = 0;
    for (Place const& target : targets) {
        if (target.first >= shared) break;
        if (target.first > cleared) clear_old_content_(range_of(block, cleared, target.first - cleared));
        cleared = target.end;
    }
    if (cleared < shared) clear_old_content_(range_of(block, cleared, shared - cleared));
    return true;
}

}  // namespace foundation::detail
