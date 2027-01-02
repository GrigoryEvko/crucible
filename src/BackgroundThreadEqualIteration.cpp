// The compare of a cut iteration with the last region of the build stage (crucible/RegionBase.h).
// The build stage calls equals_base_ before it builds a work, and it builds no equal one.

#include <crucible/BackgroundThread.h>

#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/RegionBase.h>
#include <crucible/ScalarTail.h>
#include <crucible/TensorFields.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <foundation/core/FieldPairs.h>

#include "EntryFacts.h"
#include "TraceBuildMap.h"

#include <cstddef>
#include <cstdint>

namespace crucible {

namespace {

struct RecordRule {
    using left_out = ChangesEachIteration;
};

// The compare of the records looks at its answer one time for so many records, so it has no
// branch for each one, and it reads few records past the first one that differs.
constexpr std::size_t kRecordsInBlock = 64;

// True when the scalars of the two ops are equal.  The two have the same count and the same
// kinds.  A data scalar is an input of the region, so its value stays out.  O(kScalarSlots).
[[nodiscard]] bool has_equal_scalars(TraceRing::Entry const& now, TraceEntry const& held) noexcept {
    uint32_t data_left = held.scalar_kinds.data_slots().bits();
    bool is_equal = true;
    for (const auto [live, recorded] : now.scalar_values.view()
                                           .prefix_up_to(held.num_scalar_args())
                                           .walk()
                                           .try_zip(held.scalar_args().walk())
                                           .expect("an entry of a region has at most kScalarSlots scalars")) {
        is_equal &= (data_left & 1u) != 0 || *live == *recorded;
        data_left >>= 1;
    }
    return is_equal;
}

// The same for the tails of the two ops.  O(the scalars of the tail).
[[nodiscard]] bool has_equal_tail(ScalarTail const& now, ::fixy::View<ScalarTailSlot const> held) noexcept {
    if (now.size() != held.size()) return false;
    uint32_t position = 0;
    for (ScalarTailSlot const& recorded : held) {
        ScalarTailSlot live = now.slot(TailIndex::check(position).expect("the two tails have one size"));
        if (live.role == TailRole::DATA) live.value = recorded.value;
        if (!::foundation::core::equal_fields<TailHashRule>(live, recorded)) return false;
        ++position;
    }
    return true;
}

// True when the held op at index is the op of the region, apart from its records.
[[nodiscard]] bool is_equal_op(PendingOps const& ops, uint64_t index, PendingOps::HeldOp const& now,
                               TraceEntry const& held) noexcept {
    // The binding names each array of an op, so an array that a person adds stops the build
    // here.  The walk of the records reads the metadata.  The sources and the slot ids follow
    // from the wiring.
    [[maybe_unused]] const auto [output_slot_ids, input_slot_ids, input_sources, input_metas, output_metas, scalar_args,
                                 scalar_tail, output_sources] = TraceEntry::run_indexes();
    // A raw entry can name a data slot past its scalars, and the build refuses such an op.
    if (now.entry.data_slots().is_none()) return false;
    const bool has_equal_counts = now.entry.num_inputs == held.num_inputs()
                               && now.entry.num_outputs == held.num_outputs()
                               && now.entry.num_scalar_args == held.num_scalar_args();
    if (!has_equal_counts) return false;
    TraceEntry live{};
    write_entry_facts(live, now.entry,
                      EntryPlace{.scope_hash = now.scope_hash, .callsite_hash = now.callsite_hash, .depth = now.depth});
    if (!::foundation::core::equal_fields<TraceEntry::IterationRule>(live, held)) return false;
    if (!has_equal_scalars(now.entry, held)) return false;
    return now.has_tail ? has_equal_tail(ops.read_tail_of(index), held.scalar_tail()) : held.num_tail_scalars() == 0;
}

// The start of the records of the held ops when each op is the op of the base at its place, or
// no value.  The records of the ops are one run, as the build asks.  The start is the index none
// when no op has a record.  O(the ops and their tails).
[[nodiscard]] ::fixy::Option<MetaIndex> find_records_of_equal_ops(PendingOps const& ops,
                                                                  RegionBase const& base) noexcept {
    MetaIndex start = MetaIndex::none();
    uint64_t records = 0;
    uint64_t index = 0;
    for (TraceEntry const& held : base.ops) {
        const PendingOps::HeldOp now = ops.read_op(index);
        if (!is_equal_op(ops, index, now, held)) return ::fixy::none;
        const uint32_t tensors = uint32_t{held.num_inputs()} + uint32_t{held.num_outputs()};
        if (now.meta_start.is_valid()) {
            if (!start.is_valid()) start = now.meta_start;
            if (now.meta_start.raw() != start.raw() + records) return ::fixy::none;
        } else if (tensors != 0) {
            // The log refused the records of the op, and the build refuses the work.
            return ::fixy::none;
        }
        records += tensors;
        ++index;
    }
    return ::fixy::some(start);
}

// The walk of the records of the new iteration beside the records of the base.
struct RecordWalk {
    ::fixy::View<TensorMeta const> metas;
    ::fixy::View<SlotId const> slot_ids;
    // The key of each slot in the new iteration, from its first sight on.
    ::fixy::View<StorageKey> keys;
    std::size_t position = 0;
    uint32_t slots_seen = 0;
    // The tensors with no address, and whether the generation of one of them changed.
    uint32_t empties = 0;
    bool has_moved_empty = false;
    bool has_moved_key = false;

    // True when each record of the run is equal to the record of the base at its place, and
    // each slot has one key.  The walk ends at the block of the first difference.
    [[nodiscard]] bool compare(::fixy::View<TensorMeta const> run) noexcept {
        std::size_t in_block = 0;
        bool is_equal = true;
        for (TensorMeta const& now : run) {
            is_equal &= compare_record_(now, *metas.get(position).expect("the run holds the records of the base"),
                                        *slot_ids.get(position).expect("each record of the base has a slot id"));
            ++position;
            if (++in_block == kRecordsInBlock) {
                if (!is_equal) return false;
                in_block = 0;
            }
        }
        return is_equal;
    }

private:
    [[nodiscard]] CRUCIBLE_INLINE bool compare_record_(TensorMeta const& now, TensorMeta const& held,
                                                       SlotId slot) noexcept {
        // The build asks a tensor for its address and its storage for a known generation, so the
        // two answers are facts of the record.
        const bool is_equal = ::foundation::core::equal_fields<RecordRule>(now, held)
                            & (now.data_ptr.is_none() == held.data_ptr.is_none())
                            & (now.storage_generation.is_known() == held.storage_generation.is_known());
        const bool is_moved = !(now.data_ptr == held.data_ptr) || !(now.storage_generation == held.storage_generation);
        if (held.data_ptr.is_none()) {
            ++empties;
            has_moved_empty |= is_moved;
            return is_equal;
        }
        has_moved_key |= is_moved;
        // The build numbers the slots in the order of their first sight.
        const StorageKey key = storage_key(now);
        if (slot.raw() == slots_seen) {
            *keys.get(slots_seen).expect("the base has a key for each slot") = key;
            ++slots_seen;
            return is_equal;
        }
        return is_equal && slot.raw() < slots_seen && *keys.get(slot.raw()).expect("the slot was seen") == key;
    }
};

}  // namespace

RegionBase BuiltRegion::Parts::base() const noexcept {
    return RegionBase{
        .ops = ops(),
        .metas = parcel.view<kMetas>(),
        .slot_ids = parcel.view<kSlotIds>(),
        .num_slots =
            ::fixy::narrow<uint32_t>(parcel.view<kSlots>().size()).expect("a slot id counts the slots of a region"),
        .slot_keys = slot_keys,
        .numerics = numerics};
}

RegionBase BackgroundThread::base_of_message_(BgGraphPublish const& message) noexcept {
    return message.payload.match([](BuiltRegion::Parts const& parts) noexcept { return parts.base(); },
                                 [](BgGraphCommit const&) noexcept { return RegionBase{}; },
                                 [](RepeatedRegion const&) noexcept { return RegionBase{}; });
}

// Complexity: O(the slots).
bool BackgroundThread::has_one_slot_for_each_key_(TraceBuildState& state, ::foundation::effects::Alloc a,
                                                  ::fixy::View<StorageKey const> keys) noexcept {
    if (state.start_map(a).is_err()) return false;
    uint32_t slot = 0;
    for (StorageKey const& key : keys) {
        if (state.insert_storage(a, key, StorageSource{}, SlotId{slot}).old_slot.is_valid()) return false;
        ++slot;
    }
    return !state.has_lost_a_storage();
}

// The number of a storage is the count of the tensors before the first one on it.
uint32_t BackgroundThread::number_storage_(TraceBuildState& state, ::foundation::effects::Alloc a,
                                           StorageGeneration generation, uint32_t next) noexcept {
    const SlotId first =
        state.insert_storage(a, StorageKey{.generation = generation}, StorageSource{}, SlotId{next}).old_slot;
    return first.is_valid() ? first.raw() : next;
}

// A compare that gets no memory gives false.  The stage then builds the work, which is right for an equal
// iteration too, or the build refuses it for the same reason.
bool BackgroundThread::equals_base_(BuildState& build, MetaLogConsumerView meta_log, ::foundation::effects::Alloc a,
                                    BgBuildWork const& work) noexcept {
    RegionBase const& base = build.base;
    if (!base.is_some() || work.numerics != base.numerics || work.ops.size() != base.ops.size()) return false;
    CRUCIBLE_LET_ELSE(start, find_records_of_equal_ops(work.ops, base), false);
    // An iteration with no tensor has no record and no storage, so its ops are all of it.
    if (base.metas.size() == 0) return true;
    // The floors of the messages before this work are at most its first record, and the publish
    // stage releases no record past them.  So the run stays in the log up to the end of this call.
    CRUCIBLE_LET_ELSE(run, mint_published_run(meta_log, start, MetaIndex{start.raw() + base.metas.size()}), false);

    return build.scratch.arena.with_epoch([&state = build.trace, &base, meta_log, a,
                                           run](TraceScratch::Epoch& scratch) noexcept {
        CRUCIBLE_LET_ELSE(keys, scratch.array(a, base.num_slots, StorageKey{}), false);
        RecordWalk walk{.metas = base.metas, .slot_ids = base.slot_ids, .keys = keys.view()};
        if (!meta_log->walk_run(run,
                                [&walk](::fixy::View<TensorMeta const> part) noexcept { return walk.compare(part); }))
            return false;
        // With no moved key, the keys of the two iterations are the same ones.
        if (walk.has_moved_key
            && (!base.slot_keys.has_one_slot_for_each_key() || !has_one_slot_for_each_key_(state, a, keys.view())))
            return false;
        if (!walk.has_moved_empty) return true;

        // The tensors with no address.  Each gets the number of its storage, in the base and
        // then in the new iteration, and the two rows of numbers must be equal.
        CRUCIBLE_LET_ELSE(numbers_run, scratch.array(a, walk.empties, uint32_t{0}), false);
        const ::fixy::View<uint32_t> numbers = numbers_run.view();
        if (state.start_map(a).is_err()) return false;
        uint32_t next = 0;
        for (TensorMeta const& held : base.metas) {
            if (!held.data_ptr.is_none()) continue;
            *numbers.get(next).expect("the walk counted each of these tensors") =
                number_storage_(state, a, held.storage_generation, next);
            ++next;
        }
        if (state.has_lost_a_storage() || state.start_map(a).is_err()) return false;
        next = 0;
        const bool has_equal_numbers =
            meta_log->walk_run(run, [&state, &next, a, numbers](::fixy::View<TensorMeta const> part) noexcept {
                for (TensorMeta const& now : part) {
                    if (!now.data_ptr.is_none()) continue;
                    if (number_storage_(state, a, now.storage_generation, next)
                        != *numbers.get(next).expect("the two iterations have as many of these tensors"))
                        return false;
                    ++next;
                }
                return true;
            });
        return has_equal_numbers && !state.has_lost_a_storage();
    });
}

}  // namespace crucible
