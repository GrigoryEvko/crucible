// The body of the memory plan of crucible/BackgroundThread.h:
// compute_memory_plan, the packing that gives each internal slot of a region
// its offset in one pool.  The publish stage of the pipeline calls it for
// each region that it publishes.  The judgments of a plan that
// crucible/PlanLoad.h declares stand here too.
//
// The memory plan is a unit of its own, so its compile runs beside the
// compile of the pipeline unit src/BackgroundThread.cpp.
//
// Packing
//   The lives of all slots are known, so the packing does not follow the order
//   of the ops.  It takes the slots in one fixed order: the larger size first,
//   then the longer life, then the earlier birth, then the lower slot id.  Each
//   slot gets the lowest offset at which no placed slot of an overlapping life
//   holds one of its bytes.  Two slots never compare equal in this order, so
//   the same slots give the same offsets on each run and on each host.
//
//   The longer life goes first because a long slot meets more slots.  A long
//   slot that comes late finds no hole that is free over its whole life.
//
// Rounds
//   A search among all placed slots takes a time that grows with the square of
//   the count of slots.  So the packing works in rounds of kRoundSlots slots.
//   A slot searches among the slots of its own round.  It sees the rounds before
//   only as the highest top over its life (OpTops), so it can miss a hole
//   there.  A plan of at most kRoundSlots slots has one round and misses none.
//   Thus the time grows only with the count of slots above that count.

#include <crucible/BackgroundThread.h>

#include <crucible/PlanLoad.h>
#include <crucible/PoolAllocator.h>
#include <fixy/Core.h>
#include <foundation/core/Sort.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible {

namespace {

// The largest count of ops that a plan covers: the leaves of an OpTops of the
// longest period that the detector finds.
constexpr uint32_t kMaxPlanOps =
    ::fixy::bit_ceil(IterationDetector::MAX_PERIOD).expect("the longest period is below 2^31 ops");

// The count of slots of one round (the rounds).
constexpr std::size_t kRoundSlots = std::size_t{1} << 14;

// The life of a slot in ops.  The slot lives at both ends.
struct OpLife {
    uint32_t birth = 0;
    uint32_t death = 0;
};

[[nodiscard]] constexpr OpLife life_of(TensorSlot const& slot) noexcept {
    return OpLife{.birth = slot.birth_op.raw(), .death = slot.death_op.raw()};
}

[[nodiscard]] constexpr bool lives_overlap(OpLife first, OpLife second) noexcept {
    return first.birth <= second.death && second.birth <= first.death;
}

// The bytes that a slot takes in the pool, or no value when the rounding to the
// alignment does not fit in 64 bits.
[[nodiscard]] constexpr ::fixy::Option<uint64_t> find_span(TensorSlot const& slot) noexcept {
    return ::fixy::align_up(slot.nbytes, uint64_t{PoolAllocator::ALIGNMENT});
}

// The bytes that a checked slot takes in the pool.
[[nodiscard]] constexpr uint64_t span_of(TensorSlot const& slot) noexcept {
    return find_span(slot).expect("a check before refused each span that does not fit");
}

// True when the slot takes bytes of the pool.  An external slot has its own
// allocation, and a slot of zero bytes shares no byte at any offset.
[[nodiscard]] constexpr bool takes_pool_bytes(TensorSlot const& slot) noexcept {
    return !slot.is_external && slot.nbytes != 0;
}

// The slot of an id that ids_of_pool_slots gave.
[[nodiscard]] TensorSlot const& slot_of(::fixy::View<TensorSlot const> slots, uint32_t id) noexcept {
    return *slots.get(id).expect("each id of the packing is a position of the slots");
}

// The highest top of the placed slots at each op.  A top is the end of a slot in
// the pool.
//
// The ops are the leaves of a tree in two arrays.  Node 1 is the root, the
// children of a node are twice its number and one more, and the leaves are the
// last half of `most`.  `most` holds the highest top in the ops of a node.
// `whole` holds the highest top that a raise gave to all ops of an inner node.
// A raise writes only the nodes that split its life and the nodes above its two
// ends.  Complexity: O(log ops) for each call.
class OpTops {
    ::fixy::View<uint64_t> most_;
    ::fixy::View<uint64_t> whole_;

    [[nodiscard]] uint32_t first_leaf_() const noexcept {
        return ::fixy::narrow<uint32_t>(whole_.size()).expect("the leaves are at most kMaxPlanOps");
    }

    static void raise_(uint64_t& held, uint64_t top) noexcept { held = ::fixy::max(held, top); }

    void raise_node_(uint32_t node, uint64_t top) const noexcept {
        raise_(detail::csr_element_(most_, node), top);
        if (node < first_leaf_()) raise_(detail::csr_element_(whole_, node), top);
    }

public:
    // The two arrays hold zeros, and `most` has twice the count of `whole`,
    // which is a power of two and at least the count of the ops.
    OpTops(::fixy::View<uint64_t> most, ::fixy::View<uint64_t> whole) noexcept : most_{most}, whole_{whole} {
        CRUCIBLE_PRE(most.size() == 2 * whole.size());
    }

    // The highest top at an op of the life.
    [[nodiscard]] uint64_t highest_over(OpLife life) const noexcept {
        uint64_t highest = 0;
        uint32_t low = first_leaf_() + life.birth;
        uint32_t end = first_leaf_() + life.death + 1;
        for (uint32_t node = low / 2; node != 0; node /= 2)
            raise_(highest, detail::csr_element_(whole_, node));
        for (uint32_t node = (end - 1) / 2; node != 0; node /= 2)
            raise_(highest, detail::csr_element_(whole_, node));
        for (; low < end; low /= 2, end /= 2) {
            if (low % 2 == 1) raise_(highest, detail::csr_element_(most_, low++));
            if (end % 2 == 1) raise_(highest, detail::csr_element_(most_, --end));
        }
        return highest;
    }

    // Gives each op of the life a top of at least `top`.
    void raise(OpLife life, uint64_t top) const noexcept {
        uint32_t low = first_leaf_() + life.birth;
        uint32_t end = first_leaf_() + life.death + 1;
        for (uint32_t node = low / 2; node != 0; node /= 2)
            raise_(detail::csr_element_(most_, node), top);
        for (uint32_t node = (end - 1) / 2; node != 0; node /= 2)
            raise_(detail::csr_element_(most_, node), top);
        for (; low < end; low /= 2, end /= 2) {
            if (low % 2 == 1) raise_node_(low++, top);
            if (end % 2 == 1) raise_node_(--end, top);
        }
    }

    // Takes each top back.  Complexity: O(ops).
    void clear() const noexcept {
        ::fixy::fill(most_, uint64_t{0});
        ::fixy::fill(whole_, uint64_t{0});
    }
};

// The count of the leaves of an OpTops of num_ops ops, from 1 to kMaxPlanOps.
[[nodiscard]] uint32_t count_leaves(uint32_t num_ops) noexcept {
    return ::fixy::bit_ceil(num_ops).expect("a plan covers at most kMaxPlanOps ops");
}

using SlotIds = ::fixy::HeapArray<uint32_t>;

// The ids of the slots that take bytes of the pool, from the lowest id.
[[nodiscard]] SlotIds ids_of_pool_slots(::foundation::effects::Alloc alloc,
                                        ::fixy::View<TensorSlot const> slots) noexcept {
    std::size_t count = 0;
    for (TensorSlot const& slot : slots) {
        if (takes_pool_bytes(slot)) ++count;
    }
    return ::fixy::mint_heap_array_written<uint32_t>(
        alloc, ::fixy::HeapCount<uint32_t>::expect_fits(count, "a pool has at most kMaxNumSlots slots"),
        [slots](auto& ids) noexcept {
            uint32_t id = 0;
            for (TensorSlot const& slot : slots) {
                if (takes_pool_bytes(slot)) ids.put(id);
                ++id;
            }
        });
}

// Sorts the ids stably by is_before.  Complexity: O(n log n) compares, with a
// second array of the same count.
template <class IsBefore>
void sort_ids(::foundation::effects::Alloc alloc, SlotIds& ids, IsBefore is_before) noexcept {
    SlotIds room = ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint32_t>::of(ids), uint32_t{0});
    bool is_sorted = false;
    ids = ::fixy::with_mut(std::move(ids), [&room, &is_sorted, is_before](auto run) noexcept {
        room = ::fixy::with_mut(std::move(room), [&run, &is_sorted, is_before](auto scratch) noexcept {
            is_sorted = ::foundation::core::sort_stably(std::move(run), std::move(scratch), is_before).is_ok();
        });
    });
    CRUCIBLE_FATAL_INVARIANT(is_sorted);
}

// A slot that the packing placed in the round.
struct PlacedSlot {
    uint64_t start = 0;
    uint64_t end = 0;
    OpLife life{};
};

[[nodiscard]] constexpr uint64_t start_of(PlacedSlot const& placed) noexcept { return placed.start; }

// The lowest offset from `low` on at which `span` bytes are free over the whole
// life.  The placed slots stand in the order of their starts, so the first room
// that is large enough is the lowest one.  Complexity: O(placed.size()).
[[nodiscard]] uint64_t find_room(::fixy::View<PlacedSlot const> placed, uint64_t low, uint64_t span,
                                 OpLife life) noexcept {
    for (PlacedSlot const& other : placed) {
        if (!lives_overlap(other.life, life)) continue;
        if (other.start >= ::fixy::saturating_add(low, span)) break;
        low = ::fixy::max(low, other.end);
    }
    return low;
}

// Gives each slot of the round its offset, and gives the highest end of a slot
// of the round, or no value when an end does not fit in 64 bits.  `placed` has
// room for each slot of the round, and it then holds them in the order of their
// starts.  `tops` holds the tops of the rounds before.  Complexity: O(n^2) for n
// slots of the round.
template <class PlacedRun>
[[nodiscard]] ::fixy::Option<uint64_t> pack_round(::fixy::View<TensorSlot> slots, ::fixy::View<uint32_t const> round,
                                                  OpTops tops, PlacedRun& placed) noexcept {
    uint64_t highest_end = 0;
    // No slot of the round has a larger span than its first one.
    uint64_t largest_span = 0;
    std::size_t count = 0;
    for (uint32_t const id : round) {
        TensorSlot& slot = *slots.get(id).expect("each id of the packing is a position of the slots");
        const OpLife life = life_of(slot);
        const uint64_t span = span_of(slot);
        if (count == 0) largest_span = span;
        const ::fixy::View<PlacedSlot const> earlier =
            placed.view().window(0, count).expect("the run has room for each slot of the round");

        // The rounds before end at `low`.  A slot of this round that starts more
        // than largest_span below `low` ends below it, so the search starts
        // after these slots.
        const uint64_t low = tops.highest_over(life);
        const std::size_t skipped =
            low > largest_span ? ::fixy::find_lower_bound_by_key(earlier, start_of, low - largest_span) : 0;
        const uint64_t start =
            find_room(earlier.window(skipped, count - skipped).expect("the search gives a position up to the count"),
                      low, span, life);
        CRUCIBLE_LET_ELSE(end, ::fixy::checked_add(start, span), ::fixy::none);
        slot.offset_bytes = start;
        highest_end = ::fixy::max(highest_end, end);

        // The slot goes after each slot with the same start or a lower one, and
        // the slots after it move one place up.
        const std::size_t place = ::fixy::find_lower_bound_by_key(earlier, start_of, start + 1);
        ::fixy::copy_within(placed, ::fixy::CopySource{::fixy::ElementCount{place}},
                            ::fixy::ElementCount{count - place}, ::fixy::CopyTarget{::fixy::ElementCount{place + 1}})
            .expect("the run has room for one slot more than the count");
        auto element = placed.get_mut(place).expect("the place is at most the count of the placed slots");
        *element = PlacedSlot{.start = start, .end = end, .life = life};
        ++count;
    }
    return ::fixy::some(highest_end);
}

// True when no two slots of the ids with overlapping lives share a byte.  The
// ids stand in the order of the offsets, and tops holds no top.
//
// Take two such slots.  The one that comes later meets the end of the earlier
// one in the highest top over its life, because the lives have an op in common.
// So its offset is at least that end when the test holds.  A slot whose end does
// not fit in 64 bits is no slot of a pool, and the test fails.  Complexity:
// O(n log ops).
[[nodiscard]] bool are_lives_apart(::fixy::View<TensorSlot const> slots, ::fixy::View<uint32_t const> ids_by_offset,
                                   OpTops tops) noexcept {
    for (uint32_t const id : ids_by_offset) {
        TensorSlot const& slot = slot_of(slots, id);
        if (tops.highest_over(life_of(slot)) > slot.offset_bytes) return false;
        const bool has_end = ::fixy::checked_add(slot.offset_bytes, slot.nbytes)
                                 .match(
                                     [&slot, tops](uint64_t end) noexcept {
                                         tops.raise(life_of(slot), end);
                                         return true;
                                     },
                                     []() noexcept { return false; });
        if (!has_end) return false;
    }
    return true;
}

// Sorts the ids by the offsets of their slots.
void sort_by_offset(::foundation::effects::Alloc alloc, SlotIds& ids, ::fixy::View<TensorSlot const> slots) noexcept {
    sort_ids(alloc, ids, [slots](uint32_t first, uint32_t second) noexcept {
        return slot_of(slots, first).offset_bytes < slot_of(slots, second).offset_bytes;
    });
}

// The count of ops from the first op to the last death of an internal slot, or
// the fault of a life that no region has.  Complexity: O(n).
[[nodiscard]] ::fixy::Result<uint32_t, PlanFault> count_ops(::fixy::View<TensorSlot const> slots) noexcept {
    uint32_t num_ops = 0;
    for (TensorSlot const& slot : slots) {
        if (slot.is_external) continue;
        const OpLife life = life_of(slot);
        if (life.birth > life.death) [[unlikely]]
            return ::fixy::err(PlanFault::LifeReversed);
        if (life.death >= kMaxPlanOps) [[unlikely]]
            return ::fixy::err(PlanFault::LifePastRegion);
        num_ops = ::fixy::max(num_ops, life.death + 1);
    }
    return num_ops;
}

// Adds the bytes to the word at the op.
void add_at(::fixy::HeapArray<uint64_t>& words, uint32_t op, uint64_t bytes) noexcept {
    words.update(op, [bytes](uint64_t& word) noexcept { word = ::fixy::strict_add(word, bytes); });
}

}  // namespace

// The bytes of one plan epoch: the two arrays of an OpTops of the longest plan.
// The packing and its proof use the same two arrays, one after the other.
// Complexity: compile time only.
consteval ::fixy::ByteCount PlanScratch::Arena::epoch_budget() noexcept {
    constexpr std::size_t leaves = kMaxPlanOps;
    std::size_t const most = ::fixy::epoch_run_bytes<uint64_t>(::fixy::strict_mul(std::size_t{2}, leaves));
    std::size_t const whole = ::fixy::epoch_run_bytes<uint64_t>(leaves);
    return ::fixy::ByteCount{::fixy::strict_add(most, whole)};
}

PlanScratch::PlanScratch(::fixy::ArenaBlockSize first_step) noexcept
    : arena{::fixy::mint_epoch_arena<Arena>(first_step)} {}

::fixy::Result<DagRef<MemoryPlan>, BackgroundThread::PlanRefusal>
BackgroundThread::compute_memory_plan(::foundation::effects::Alloc a, PlanTarget target,
                                      DagRef<MemoryPlan> plan_storage, PlanScratch::Epoch& scratch,
                                      ::fixy::ArenaRun<TensorSlot, DagArena> slot_run) noexcept {
    // The caller stores the slots in the plan with the frame of the plan, so
    // the packing reads them from the run.
    MemoryPlan& plan = *plan_storage;
    const ::fixy::View<TensorSlot> slots = slot_run.view();
    // A pool takes at most kMaxNumSlots slots (PoolAllocator::init), so the
    // plan refuses more before it writes a field or takes memory.
    if (slots.size() > PoolAllocator::kMaxNumSlots) [[unlikely]] {
        return ::fixy::err(PlanRefusal::SlotCountTooLarge);
    }
    plan.num_external = 0;
    plan.pool_bytes = 0;

    plan.rank = target.rank;
    plan.world_size = target.world_size;
    plan.device_capability = target.device_capability.value();
    plan.device_type = DeviceType::CPU;
    plan.device_idx = -1;
    plan.pad0 = decltype(plan.pad0){};

    // The caller gives the slots, so the lifetime of each internal slot is
    // checked here, where the slots enter the packing.  A birth after the
    // death is no life.  A death above MAX_DEATH_OP, also the none() value of
    // OpIndex, makes the count of the ops wrap.  An external slot keeps its own
    // allocation, and the packing does not read its lifetime.
    //
    // The span of an internal slot is rounded up to the alignment.  A span
    // whose rounding does not fit in 64 bits has no slot of the pool, so the
    // plan refuses the region, and no rounding gives a slot that overlaps
    // another.  A span that saturated is such a span.
    //
    // The ops name a slot by its position, and the replay registers each
    // external slot under its position.  So each slot, external or internal,
    // must have its position as its id.  The caller gives the slots, so a
    // slot with another id refuses the region.
    static constexpr uint32_t MAX_DEATH_OP = UINT32_MAX - 3;
    uint32_t num_ops = 0;
    uint32_t slot_position = 0;
    for (TensorSlot& slot : slots) {
        if (slot.slot_id != SlotId{slot_position}) [[unlikely]] {
            return ::fixy::err(PlanRefusal::SlotOutOfPlace);
        }
        ++slot_position;
        if (slot.is_external) {
            plan.num_external++;
        } else {
            CRUCIBLE_FATAL_INVARIANT(slot.birth_op.raw() <= slot.death_op.raw());
            CRUCIBLE_FATAL_INVARIANT(slot.death_op.raw() <= MAX_DEATH_OP);
            if (find_span(slot).is_none()) [[unlikely]] {
                return ::fixy::err(PlanRefusal::SpanTooLarge);
            }
            if (plan.device_type == DeviceType::CPU && slot.device_type != DeviceType::CPU) {
                plan.device_type = slot.device_type;
                plan.device_idx = slot.device_idx;
            }
            // A slot of zero bytes keeps this offset.
            slot.offset_bytes = 0;
            num_ops = ::fixy::max(num_ops, ::fixy::strict_add(slot.death_op.raw(), uint32_t{1}));
        }
    }
    if (num_ops > kMaxPlanOps) [[unlikely]] {
        return ::fixy::err(PlanRefusal::ScratchFull);
    }

    SlotIds ids = ids_of_pool_slots(a, slots);
    if (ids.size() == 0) return plan_storage;

    const uint32_t leaves = count_leaves(num_ops);
    CRUCIBLE_LET_ELSE(most_run, scratch.array<uint64_t>(a, 2 * std::size_t{leaves}, 0),
                      ::fixy::err(PlanRefusal::ScratchFull));
    CRUCIBLE_LET_ELSE(whole_run, scratch.array<uint64_t>(a, leaves, 0), ::fixy::err(PlanRefusal::ScratchFull));
    // Plain Views of two arena runs: the Views carry no brand of the arena.
    const OpTops tops{most_run.view(), whole_run.view()};

    // The order of the packing.  The ids start from the lowest one, and the
    // sort is stable, so two slots that agree in the three keys keep the order
    // of their ids.
    sort_ids(a, ids, [slots](uint32_t first_id, uint32_t second_id) noexcept {
        TensorSlot const& first = slot_of(slots, first_id);
        TensorSlot const& second = slot_of(slots, second_id);
        const uint64_t first_span = span_of(first);
        const uint64_t second_span = span_of(second);
        if (first_span != second_span) return first_span > second_span;
        const OpLife first_life = life_of(first);
        const OpLife second_life = life_of(second);
        const uint32_t first_length = first_life.death - first_life.birth;
        const uint32_t second_length = second_life.death - second_life.birth;
        if (first_length != second_length) return first_length > second_length;
        return first_life.birth < second_life.birth;
    });

    const auto round_count = ::fixy::HeapCount<PlacedSlot>::expect_fits(::fixy::min(ids.size(), kRoundSlots),
                                                                        "a round has at most kRoundSlots slots");
    ::fixy::HeapArray<PlacedSlot> placed = ::fixy::mint_heap_array(a, round_count, PlacedSlot{});
    uint64_t pool_end = 0;
    for (std::size_t begin = 0; begin < ids.size(); begin += kRoundSlots) {
        const ::fixy::View<uint32_t const> round =
            ids.view()
                .window(begin, ::fixy::min(kRoundSlots, ids.size() - begin))
                .expect("the round starts below the count of the ids and ends at most there");
        ::fixy::Option<uint64_t> round_end{};
        placed = ::fixy::with_mut(std::move(placed), [&round_end, slots, round, tops](auto run) noexcept {
            round_end = pack_round(slots, round, tops, run);
        });
        CRUCIBLE_LET_ELSE(highest_end, std::move(round_end), ::fixy::err(PlanRefusal::PoolEndOverflow));
        pool_end = ::fixy::max(pool_end, highest_end);

        // Each round before the last one is full, so `placed` holds only slots of
        // this round.
        const bool has_next_round = ids.size() - begin > kRoundSlots;
        if (!has_next_round) break;
        for (PlacedSlot const& slot : placed.view())
            tops.raise(slot.life, slot.end);
    }

    // Two slots that share a byte would give wrong results with no sign of it.
    // So the plan proves its lives on the offsets that it wrote.
    sort_by_offset(a, ids, slots);
    tops.clear();
    CRUCIBLE_FATAL_INVARIANT(are_lives_apart(slots, ids.view(), tops));

    // A pool holds at most kMaxPoolBytes bytes (PoolAllocator::init).
    if (pool_end > PoolAllocator::kMaxPoolBytes) [[unlikely]] {
        return ::fixy::err(PlanRefusal::PoolTooLarge);
    }
    plan.pool_bytes = pool_end;
    return plan_storage;
}

::fixy::Result<uint64_t, PlanFault> compute_plan_load(::foundation::effects::Alloc alloc,
                                                      ::fixy::View<TensorSlot const> slots) noexcept {
    CRUCIBLE_TRY(num_ops, count_ops(slots));
    // The sum of all spans fits in 64 bits, so no sum of a part of them wraps.
    uint64_t all_bytes = 0;
    ::fixy::HeapArray<uint64_t> born =
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint64_t>::of_width(num_ops), uint64_t{0});
    ::fixy::HeapArray<uint64_t> died =
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint64_t>::of_width(num_ops), uint64_t{0});
    for (TensorSlot const& slot : slots) {
        if (slot.is_external) continue;
        CRUCIBLE_TRY(span, find_span(slot).ok_or(PlanFault::BytesPastRange));
        CRUCIBLE_TRY(sum, ::fixy::checked_add(all_bytes, span).ok_or(PlanFault::BytesPastRange));
        all_bytes = sum;
        add_at(born, slot.birth_op.raw(), span);
        add_at(died, slot.death_op.raw(), span);
    }
    uint64_t live = 0;
    uint64_t load = 0;
    for (auto [born_here, died_here] : born.view().walk().try_zip(died.view().walk()).expect("one word for each op")) {
        live = ::fixy::strict_add(live, *born_here);
        load = ::fixy::max(load, live);
        live = ::fixy::strict_sub(live, *died_here);
    }
    return load;
}

::fixy::Result<PlanFit, PlanFault> measure_plan(::foundation::effects::Alloc alloc, MemoryPlan const& plan) noexcept {
    CRUCIBLE_TRY(load_bytes, compute_plan_load(alloc, plan.slots.view()));
    if (plan.pool_bytes < load_bytes) [[unlikely]]
        return ::fixy::err(PlanFault::PoolBelowLoad);
    return PlanFit{.pool_bytes = plan.pool_bytes, .load_bytes = load_bytes};
}

::fixy::Result<::fixy::Unit, PlanFault> check_plan_lives(::foundation::effects::Alloc alloc,
                                                         ::fixy::View<TensorSlot const> slots) noexcept {
    CRUCIBLE_TRY(num_ops, count_ops(slots));
    SlotIds ids = ids_of_pool_slots(alloc, slots);
    if (ids.size() == 0) return ::fixy::Unit{};
    sort_by_offset(alloc, ids, slots);

    const uint32_t leaves = count_leaves(num_ops);
    PlanScratch scratch{::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 16}};
    const bool is_apart =
        scratch.arena.with_epoch([alloc, slots, leaves, by_offset = ids.view()](PlanScratch::Epoch& epoch) noexcept {
            auto most_run = epoch.array<uint64_t>(alloc, 2 * std::size_t{leaves}, 0)
                                .expect("the budget holds the arrays of kMaxPlanOps ops");
            auto whole_run =
                epoch.array<uint64_t>(alloc, leaves, 0).expect("the budget holds the arrays of kMaxPlanOps ops");
            // Plain Views of two arena runs: the Views carry no brand of the arena.
            return are_lives_apart(slots, by_offset, OpTops{most_run.view(), whole_run.view()});
        });
    if (!is_apart) return ::fixy::err(PlanFault::SharedByte);
    return ::fixy::Unit{};
}

}  // namespace crucible
