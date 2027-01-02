// The bodies of the switch of region and of the list of the external reads of
// crucible/CrucibleContext.h.
//
// A switch follows a divergence, and it builds the table of a pool, so it is
// cold.  The list runs once for each start of a region, so it is cold too.  A unit
// that includes the header compiles none of them.  This unit holds no other body.
// The dispatch library of the vessel takes each member of the archive that holds
// a symbol it needs, so a body of the background pipeline beside this one would
// bring a second copy of the pipeline into that library.

#include <crucible/CrucibleContext.h>

#include <crucible/ExternalStorages.h>
#include <crucible/HeldRegions.h>
#include <crucible/MerkleDag.h>
#include <crucible/PoolAllocator.h>
#include <crucible/RegionCache.h>
#include <crucible/ScalarTail.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <foundation/AlignedBytes.h>
#include <foundation/RegionMoves.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Oracle.h>

#include <cstdint>

namespace crucible {

namespace {

// True when the pool of the plan of slots still holds the bytes of slot at
// div_pos, after the ops before div_pos ran: no slot that was born after the
// death of slot took one of its bytes.  Complexity: O(1) for a slot that lives
// up to div_pos, and O(slots) for each other one.
[[nodiscard]] bool keeps_bytes_until(::fixy::View<const TensorSlot> slots, const TensorSlot& slot,
                                     uint32_t div_pos) noexcept {
    const uint32_t death = slot.death_op.raw();
    if (death >= div_pos - 1) return true;
    return !slots.walk().any_of([&slot, death, div_pos](TensorSlot const& other) noexcept {
        const uint32_t birth = other.birth_op.raw();
        if (other.is_external || birth <= death || birth >= div_pos) return false;
        // The back of the pool checked that the end of each slot is in it, so
        // no sum wraps.
        return other.offset_bytes < slot.offset_bytes + slot.nbytes
            && slot.offset_bytes < other.offset_bytes + other.nbytes;
    });
}

// The slots of two plans that the ops before a switch wrote.  The two regions
// run the same ops there, so an output has a slot in each plan.  Each array has
// one place for each slot of its plan.
struct SlotPairs {
    // For a slot of the new plan, the slot of the old plan that holds its bytes,
    // or no slot.  The search takes the array into a frame and gives it back.
    ::fixy::HeapArray<SlotId, ::fixy::HandedOn> old_of_new{};
    // For a slot of the old plan, the slot of the new plan that has the output of
    // the last write into it, or no slot.
    ::fixy::HeapArray<SlotId, ::fixy::WithHolder> new_of_old{};
};

// The slots of the new plan that are alive across a switch: their count, and the sum of
// their bytes.
struct LiveSlots {
    uint64_t bytes = 0;
    uint32_t count = 0;
    [[maybe_unused]] uint32_t pad = 0;
};

// The tensors that an op can write.
enum class OpWrites : uint8_t {
    // The schema of the op names no written argument.
    none,
    // A tensor of the record.  The region does not keep which argument of a schema is
    // written, and an op such as _foreach_add_ gives no output, so each input counts.
    own_tensors,
    // A tensor that the record does not have: an opaque op, whose record has no tensor,
    // and an op that writes and has a tensor with no record.
    each_tensor,
};

// Complexity: O(the tail of the op).
[[nodiscard]] OpWrites writes_of(TraceEntry const& op) noexcept {
    if (op.schema_hash == kOpaqueOpSchema) return OpWrites::each_tensor;
    if (!op.flags.is_mutable() && !is_silent_writer(op.schema_hash)) return OpWrites::none;
    const bool has_left_out_tensor = op.scalar_tail().walk().any_of(
        [](ScalarTailSlot const& scalar) noexcept { return scalar.role == TailRole::LEFT_OUT; });
    return has_left_out_tensor ? OpWrites::each_tensor : OpWrites::own_tensors;
}

// Calls on_write with each external slot that an op of the region can write, one time for
// each tensor of such an op.  The key of a slot is its storage, so a write through a view
// names the slot of the whole storage.
// Complexity: O(the tensors of the region and the slots of the plan).
template <class OnWrite>
void each_external_write(RegionNode const& region, ::fixy::View<const TensorSlot> plan_slots,
                         OnWrite&& on_write) noexcept {
    const auto give_slots = [&on_write, plan_slots](::fixy::View<const SlotId> written) noexcept {
        for (const SlotId slot : written) {
            if (plan_slots.get(slot.raw()).is_some_and([](auto planned) noexcept { return planned->is_external; }))
                on_write(slot);
        }
    };
    for (const TraceEntry& op : region.ops.view()) {
        const OpWrites writes = writes_of(op);
        if (writes == OpWrites::own_tensors) {
            give_slots(op.input_slot_ids());
            give_slots(op.output_slot_ids());
        }
        if (writes == OpWrites::each_tensor) {
            uint32_t slot = 0;
            for (const TensorSlot& planned : plan_slots) {
                if (planned.is_external) on_write(SlotId{slot});
                ++slot;
            }
            return;
        }
    }
}

[[nodiscard]] bool writes_an_external(RegionNode const& region, ::fixy::View<const TensorSlot> plan_slots) noexcept {
    bool has_write = false;
    each_external_write(region, plan_slots, [&has_write](SlotId /*slot*/) noexcept { has_write = true; });
    return has_write;
}

[[nodiscard]] uint32_t count_externals(::fixy::View<const TensorSlot> plan_slots) noexcept {
    uint32_t externals = 0;
    for (const TensorSlot& slot : plan_slots)
        externals += slot.is_external ? 1 : 0;
    return externals;
}

[[nodiscard]] ::fixy::HeapArray<SlotId> mint_no_slots(::foundation::effects::Alloc allocation,
                                                      uint32_t count) noexcept {
    return ::fixy::mint_heap_array(allocation, ::fixy::HeapCount<SlotId>::of_width(count), SlotId{});
}

// The slot of an output of the op, or no slot for an output with no slot.
[[nodiscard]] SlotId slot_of_output(const TraceEntry& op, uint32_t output) noexcept {
    CRUCIBLE_LET_ELSE(sid, op.output_slot_ids().get(output), SlotId{});
    return *sid;
}

// True when an op of the region before div_pos has an output in the slot.
// Complexity: O(outputs of the prefix).
[[nodiscard]] bool has_output_before(const RegionNode& region, uint32_t div_pos, SlotId slot) noexcept {
    for (uint32_t i = 0; i < div_pos; i++) {
        if (region.op_at(i).output_slot_ids().walk().any_of([slot](SlotId sid) noexcept { return sid == slot; }))
            return true;
    }
    return false;
}

// Finds the pooled slots of alt that are alive across a switch at div_pos: each
// slot of its plan that an op before div_pos wrote and that dies at div_pos or
// later.  The place of its id in old_of_new gets the slot of old_region that the
// last of these ops wrote, and each other place gets no slot.  The call gives the
// slots that are alive, or no value when the old pool does not hold
// the bytes of one of them.  A later slot can have taken them (keeps_bytes_until),
// a later op can have written an output of another slot of alt over them, or the
// output has no slot in the old plan.  The caller gives arrays with no slot, and
// arrays of no place for the position 0.  A switch builds a pool, so the two
// allocations of the arrays add no cost to the replay of an op.  Complexity:
// O(outputs of the prefix + slots), O(slots) more for each live slot that died early
// in the old region, and O(outputs of the prefix) more for each slot that no op
// wrote.
//
// The arrays end in the caller.  A search that ended them would free them with a
// tail call, and a raise passes through the tail call of a noexcept function
// (CrucibleContext::refuse_storage_).
[[nodiscard]] ::fixy::Option<LiveSlots> find_live_sources(const RegionNode& old_region, const RegionNode& alt,
                                                          uint32_t div_pos, SlotPairs& pairs) noexcept {
    if (div_pos == 0) return ::fixy::some(LiveSlots{});
    // The two regions are compiled regions, so each has a plan.  A region with
    // no plan ends the process in each build.
    const MemoryPlan& old_plan = *old_region.plan.expect("the region of a switch has a memory plan");
    const MemoryPlan& new_plan = *alt.plan.expect("the region of a switch has a memory plan");
    const ::fixy::View<const TensorSlot> old_slots = old_plan.slots.view();
    const ::fixy::View<const TensorSlot> new_slots = new_plan.slots.view();

    for (uint32_t i = 0; i < div_pos; i++) {
        const auto& old_te = old_region.op_at(i);
        const auto& new_te = alt.op_at(i);

        // Armed in a release build.  The loop below pairs the outputs of the two
        // ops.  The ops of the prefix carry identical schema and shape hashes,
        // which is exactly why unequal output counts mean that the pair of regions
        // is damaged.
        CRUCIBLE_FATAL_INVARIANT(old_te.num_outputs() == new_te.num_outputs());

        // Each id names a slot of its own plan, and a set at an id past the slots
        // ends the process.  Two ops can write one slot, and the last one leaves
        // its bytes there.  So each write replaces what the arrays held.
        for (uint32_t output = 0; output < new_te.num_outputs(); ++output) {
            const SlotId old_sid = slot_of_output(old_te, output);
            const SlotId new_sid = slot_of_output(new_te, output);
            if (new_sid.is_valid()) pairs.old_of_new.set(new_sid.raw(), old_sid);
            if (old_sid.is_valid()) pairs.new_of_old.set(old_sid.raw(), new_sid);
        }
    }

    // One scope over the sources and the slots of the new plan: each index names a
    // slot and its source.
    auto [live_slots, old_of_new] = ::fixy::with_mut(std::move(pairs.old_of_new), [&](auto run) noexcept {
        return ::fixy::mint_branded_scope(std::move(run), [&](auto& writer) noexcept -> ::fixy::Option<LiveSlots> {
            const auto sources = writer.view();
            const auto slots = sources.parallel(new_slots).expect("the caller gives one place for each slot");
            LiveSlots live{};
            uint32_t new_id = 0;
            for (const auto place : writer.indices()) {
                const TensorSlot& new_slot = slots.at(place);
                const SlotId new_sid{new_id++};
                const bool is_alive = !new_slot.is_external && new_slot.nbytes != 0 && new_slot.birth_op.raw() < div_pos
                                   && new_slot.death_op.raw() >= div_pos;
                if (!is_alive) {
                    writer.set(place, SlotId{});
                    continue;
                }
                const SlotId old_sid = sources.at(place);
                if (!old_sid.is_valid()) {
                    if (has_output_before(alt, div_pos, new_sid)) return ::fixy::none;
                    // No op wrote the slot, so it has no content.
                    continue;
                }
                const TensorSlot& old_slot =
                    *old_slots.get(old_sid.raw()).expect("the caller gives one place for each slot of the old plan");
                const bool holds_last_write =
                    *pairs.new_of_old.get(old_sid.raw()).expect("the caller gives one place for each slot") == new_sid;
                // The pool of the old region never held the bytes of an external slot.
                if (old_slot.is_external || !holds_last_write || !keeps_bytes_until(old_slots, old_slot, div_pos))
                    return ::fixy::none;
                ++live.count;
                live.bytes += new_slot.nbytes;
            }
            return ::fixy::some(live);
        });
    });
    pairs.old_of_new = std::move(old_of_new);
    return live_slots;
}

// A move of the live slots inside the old block saves at least the clear of the live bytes, and
// the search for its order costs its time for each slot.  On three real plans with 19 to 150
// live slots, two blocks are faster up to 2 KiB for each slot, and the one block is faster from
// 3.7 KiB on.
constexpr uint64_t kBytesOfOneSearch = 4096;
// A large pool with a few small slots moves too: the search then costs about one percent of the
// clear of the pool, and the switch needs one pool in place of two.
constexpr uint64_t kPoolShareOfSearch = 64;

// True when a move of the live slots inside the old block costs no more time than a copy into a
// new one.
[[nodiscard]] constexpr bool is_move_cheaper(const MemoryPlan& new_plan, LiveSlots live) noexcept {
    return live.bytes + new_plan.pool_bytes / kPoolShareOfSearch >= live.count * kBytesOfOneSearch;
}

// The moves of the live slots from their places in the old plan to their places in the new
// one.  A slot takes the bytes that it has in the two plans.  Complexity: O(slots).
[[nodiscard]] ::fixy::HeapArray<::foundation::ByteMove>
mint_live_moves(::foundation::effects::Alloc allocation, const MemoryPlan& old_plan, const MemoryPlan& new_plan,
                ::fixy::View<const SlotId> sources, uint32_t live_slots) noexcept {
    using Move = ::foundation::ByteMove;
    return ::fixy::mint_heap_array_written<Move>(
        allocation, ::fixy::HeapCount<Move>::of_width(live_slots),
        [old_slots = old_plan.slots.view(), new_slots = new_plan.slots.view(), sources](auto& moves) noexcept {
            for (auto [new_slot, source] : new_slots.walk().try_zip(sources.walk()).expect("one place for each slot")) {
                if (!source->is_valid()) continue;
                const TensorSlot& old_slot =
                    *old_slots.get(source->raw()).expect("the search keeps each old slot id below its count");
                const ::fixy::ByteCount nbytes{::fixy::min(old_slot.nbytes, new_slot->nbytes)};
                const ::foundation::ByteWindow bytes{
                    ::fixy::side_as<::foundation::core::side::WindowStart>(::fixy::ByteCount{old_slot.offset_bytes}),
                    ::fixy::side_as<::foundation::core::side::WindowLength>(nbytes)};
                moves.put(Move{bytes, ::fixy::side_as<::foundation::core::side::MoveTarget>(
                                          ::fixy::ByteCount{new_slot->offset_bytes})});
            }
        });
}

// The block of a pool whose live slots did not move.  It holds each byte as it was.
using UnmovedPool = ::foundation::UnmovedRegion<PoolAllocator::ALIGNMENT>;

// Calls body with the count of a pool at the alignment that the pool takes for its size.  A
// live slot has a byte, so its pool has one too.
template <class Body>
[[nodiscard]] auto with_pool_count(uint64_t pool_bytes, Body body) noexcept {
    constexpr ::fixy::Fmt<> kBound{"the plan of a region bounds its pool, and a live slot has a byte"};
    if (PoolAllocator::is_huge_pool(pool_bytes))
        return body(::fixy::BlockBytes<crucible::warden::kHugePageBytes>::check(pool_bytes).expect(kBound));
    return body(::fixy::BlockBytes<PoolAllocator::ALIGNMENT>::check(pool_bytes).expect(kBound));
}

// Moves the live slots to their new places inside the block of the old pool, and gives the
// block with the count of the new one, so the two pools do not stand at one time.  sources
// holds the slot of the old plan for the id of each live slot, as for copy_live_slots_.
// UnmovedPool gives the block back as it was in two cases:
//   - The new pool does not fit in the block (the fit of foundation/RegionMoves.h), as for
//     another size class or a far memory node.
//   - The host gives no room for the slots that wait for each other in a cycle.
// The function stands out of line, so a switch that moves no slot pays nothing for it.  GCC gives
// a function of one file the frequency of its one call, which it takes for rare, and compiles a
// rare function for size.  The attribute hot keeps the loops over the slots fast.
// Complexity: O(slots), the order of the moves, and the bytes of the pool.
[[nodiscard, gnu::noinline, gnu::hot]] ::fixy::Result<PoolBlock, UnmovedPool>
move_live_slots(::foundation::effects::Alloc allocation, PoolBlock old_pool, const MemoryPlan& old_plan,
                const MemoryPlan& new_plan, ::fixy::View<const SlotId> sources, uint32_t live_slots) noexcept {
    const auto can_hold = [&old_pool](auto bytes) noexcept { return ::foundation::can_hold_region(old_pool, bytes); };
    if (!with_pool_count(new_plan.pool_bytes, can_hold)) return ::fixy::err(UnmovedPool{std::move(old_pool)});
    const ::fixy::HeapArray<::foundation::ByteMove> moves =
        mint_live_moves(allocation, old_plan, new_plan, sources, live_slots);
    return with_pool_count(new_plan.pool_bytes, [&](auto bytes) noexcept {
        return ::foundation::move_region(allocation, std::move(old_pool), bytes, moves.view());
    });
}

}  // namespace

::fixy::Result<::fixy::Unit, ActivationRefusal>
CrucibleContext::switch_region(RegionCache const& cache, RegionCache::Slot slot, uint32_t div_pos) noexcept {
    CRUCIBLE_PRE(plan_.is_some());
    const DagRef<RegionNode const> alt =
        cache.region_of(*table_, slot).expect("the cache gives the slot of an entry that holds a lease");
    CRUCIBLE_LET_ELSE(new_plan, alt->plan.option(), ::fixy::err(ActivationRefusal::no_plan));

    // The count of the ops whose results the old pool can hold.  A slot gets its
    // content through its address alone, and the first door that gives an address
    // backs the pool.  So a planned pool holds no result of an op before div_pos,
    // and a switch of it loses none.
    const bool was_backed = pool_.is_backed();
    const uint32_t kept_ops = was_backed ? div_pos : 0;

    // The slots of the new region that are alive across the switch, with the slots
    // of the old plan that hold their bytes.  With no kept op, no slot is alive.
    // The search reads the old region through the lease of the guard at the call,
    // and the guard still holds it.
    const RegionNode& old_region =
        *table_->region_of(guard_).expect("a compiled context holds the lease of the region that it replays");
    const MemoryPlan& old_plan = *old_region.plan.expect("the region of a compiled context has a memory plan");
    SlotPairs pairs{.old_of_new = mint_no_slots(allocation_, kept_ops == 0 ? 0 : new_plan->num_slots()),
                    .new_of_old = mint_no_slots(allocation_, kept_ops == 0 ? 0 : old_plan.num_slots())};
    CRUCIBLE_LET_ELSE(live_slots, find_live_sources(old_region, *alt, kept_ops, pairs),
                      ::fixy::err(ActivationRefusal::lost_slot));

    if (live_slots.count == 0) {
        // The new region reads no byte of the old pool.  So the old pool ends
        // before the new one asks for storage, and the two never live at one
        // time.  The new pool has the state of the old one, so a planned pool
        // takes no block here either.  A refusal here finds the plan gone, the old
        // pool ended and the guard still on the old region.  The context records
        // after it, with no plan, no region and no lease.
        stop_replay_();
        const bool has_pool =
            pool_.init(allocation_, *new_plan).is_ok() && (!was_backed || pool_.back(allocation_, *new_plan).is_ok());
        if (!has_pool) [[unlikely]]
            return ::fixy::err(refuse_storage_());
    } else {
        // The engine lets the old region go, and the lease change below binds it
        // to the new region.
        engine_.clear_();
        PoolBlock old_pool = pool_.detach();
        // The listed reads name slots of the old plan.
        drop_external_reads_();
        // The live slots move inside the old block when that is no slower, so the two
        // pools do not stand at one time.  Else the new pool takes its own block, and
        // the slots go there from the old one.
        //
        // A refusal here finds the engine clear, the pool empty, and the plan and the
        // guard still on the old region.  The context records after it, with no
        // plan, no region and no lease, and the old bytes end with this call.  That
        // is the state that a divergence with no alternative region gives: there the
        // caller deactivates the context, and the pool of the old region ends too.
        // The front end ran each op before the divergence itself, so the record of
        // the next ops reads no byte of the old pool.
        bool has_moved = false;
        bool has_storage = true;
        if (is_move_cheaper(*new_plan, live_slots)) {
            old_pool = move_live_slots(allocation_, std::move(old_pool), old_plan, *new_plan, pairs.old_of_new.view(),
                                       live_slots.count)
                           .match(
                               [&](PoolBlock moved_pool) noexcept {
                                   has_moved = true;
                                   has_storage =
                                       pool_.start_plan(allocation_, *new_plan, std::move(moved_pool)).is_ok();
                                   return PoolBlock{};
                               },
                               [](UnmovedPool unmoved) noexcept { return std::move(unmoved).into_block(); });
        }
        if (!has_moved) {
            has_storage = pool_.init(allocation_, *new_plan).is_ok() && pool_.back(allocation_, *new_plan).is_ok();
            if (has_storage) [[likely]]
                copy_live_slots_(old_plan.slots.view(), new_plan->slots.view(), old_pool.view(),
                                 pairs.old_of_new.view());
        }
        if (!has_storage) [[unlikely]]
            return ::fixy::err(refuse_storage_());
    }

    // The guard takes the lease of the new region first, and then ends the lease
    // of the old one (the life of a region of crucible/HeldRegions.h).  The plan
    // changes with the region.
    lend_guard_(cache, slot);
    plan_ = ::fixy::some(new_plan);

    // Replay the prefix the two regions share, so the new region resumes where
    // the old one diverged.
    auto av = engine_.active_view_();
    for (uint32_t i = 0; i < div_pos; i++) {
        // The engine was just pointed at alt, and these are alt's own hashes read
        // back in order, so a step with no match means that the cursor of the
        // engine is out of step.  The data is not bad.  The expect ends the
        // process in each build, and it runs once for each op of the shared
        // prefix, at the switch of a region only.
        static_cast<void>(engine_.advance(alt->op_at(i).schema_hash, alt->op_at(i).shape_hash, av)
                              .matched()
                              .expect("the own hashes of a region match its ops at the switch of the region"));
    }

    // Leaving the region on the old region while the engine has moved to the new
    // one is the torn pair the activation contract guards against.
    CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, holds_pair_(alt, new_plan));
    return ::fixy::Unit{};
}

void CrucibleContext::copy_live_slots_(::fixy::View<const TensorSlot> old_slots,
                                       ::fixy::View<const TensorSlot> new_slots, ::fixy::View<const uint8_t> old_pool,
                                       ::fixy::View<const SlotId> sources) noexcept {
    uint32_t new_id = 0;
    for (auto [new_slot, source] : new_slots.walk().try_zip(sources.walk()).expect("one place for each slot")) {
        const SlotId new_sid{new_id++};
        if (!source->is_valid()) continue;
        const TensorSlot& old_slot =
            *old_slots.get(source->raw()).expect("the search keeps each old slot id below its count");
        const uint64_t nbytes = ::fixy::min(old_slot.nbytes, new_slot->nbytes);
        const ::fixy::View<const uint8_t> bytes =
            old_pool.window(old_slot.offset_bytes, nbytes).expect("the old back kept each slot in its pool");
        pool_.copy_into_slot_(new_sid, bytes);
    }
}

void CompiledScope::list_external_reads(OpIndex resume_op) & noexcept {
    using ExternalRead = CrucibleContext::ExternalRead;
    CrucibleContext& context = *context_;
    const RegionNode& region = context.active_region_node_();
    const ::fixy::View<const TensorSlot> plan_slots = plan_->slots.view();
    if (context.use_ == ReplayUse::compute) context.results_.start(context.allocation_, region, plan_slots, resume_op);
    // Calls on_read with each input of an external slot.
    const auto each_external_read = [&region, plan_slots](auto&& on_read) noexcept {
        for (uint32_t i = 0; i < region.num_ops(); i++) {
            const TraceEntry& te = region.op_at(i);
            const ::fixy::View<const SlotId> slots = te.input_slot_ids();
            for (uint16_t input = 0; input < te.num_inputs(); input++) {
                const SlotId slot = *slots.get(input).expect("the input arrays of an entry hold one count");
                for (const CrucibleContext::ExternalSlotId external : CrucibleContext::external_slot_(plan_slots, slot))
                    on_read(ExternalRead{OpIndex{i}, external, InputPosition{input}});
            }
        }
    };
    uint32_t count = 0;
    each_external_read([&count](const ExternalRead& /*read*/) noexcept { ++count; });
    uint32_t filled = 0;
    // The position of the first read of resume_op or of a later op, or the count for no such
    // read.
    uint32_t next_read = count;
    // The lease writes each read once, in order, so a read needs no
    // default value.  The second pass gives the reads that the first
    // pass counted.  The writer captures only the parts that it reads and
    // writes, so it reaches no other member of the context.
    // The rows start empty, so the first read of each slot takes its storage.
    ExternalStorages& storages = context.external_storages_;
    storages.start(context.allocation_,
                   ::fixy::narrow<uint32_t>(plan_slots.size()).expect("the slots of a plan fit a slot id"));
    context.external_reads_ = ::fixy::mint_heap_array_written<ExternalRead>(
        context.allocation_, ::fixy::HeapCount<ExternalRead>::of_width(count),
        [&each_external_read, &next_read, &filled, &storages, count,
         resume_op](::fixy::WriteLease<ExternalRead>& lease) noexcept {
            each_external_read([&](const ExternalRead& read) noexcept {
                lease.put(ExternalRead{.op = read.op,
                                       .slot = read.slot,
                                       .input = read.input,
                                       .is_first = storages.note_read(read.slot.slot()),
                                       .pad = 0});
                if (next_read == count && read.op.raw() >= resume_op.raw()) next_read = filled;
                ++filled;
            });
        });
    const ::fixy::View<const ExternalRead> reads = context.external_reads_.view();
    context.place_read_cursor_(next_read, CrucibleContext::op_of_read_(reads, next_read),
                               CrucibleContext::op_of_read_(reads, 0));
    if (!writes_an_external(region, plan_slots)) return;
    storages.start_writes(context.allocation_, count_externals(plan_slots));
    each_external_write(region, plan_slots, [&storages](SlotId slot) noexcept { storages.note_write(slot); });
    uint32_t position = 0;
    for (const ExternalRead& read : context.external_reads_.view()) {
        if (read.is_first) storages.note_first_read(read.slot.slot(), position);
        ++position;
    }
}

}  // namespace crucible
