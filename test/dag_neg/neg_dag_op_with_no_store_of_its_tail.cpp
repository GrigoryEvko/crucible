// Negative compile test.  This file must fail to compile.
//
// The load of a region gives what its stores filled to TraceEntry::require_each_run
// (crucible/MerkleDag.h).  This code stores the scalars, the inputs and the outputs of an
// op and not its tail, as a load from before an edit that adds an array.  The loaded op
// would have no tail in silence.
//
// Expected diagnostic: no store filled the run at the index 6 of the eight arrays.

#include <crucible/MerkleDag.h>

int main() {
    ::fixy::BumpArena<crucible::DagArena> arena = ::fixy::mint_bump_arena<crucible::DagArena>(
        ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{4096}});
    ::foundation::core::with_arena_frame(arena, [](auto& frame) noexcept -> void {
        const auto alloc = ::foundation::effects::testing::test().alloc;
        auto ops = crucible::make_op_run(alloc, frame, 1);
        const auto op = crucible::hold_op(ops, 0);
        auto slot_ids = frame.array(alloc, 1, crucible::SlotId{});
        auto sources = frame.array(alloc, 1, crucible::StorageSource{});
        auto metas = frame.array(alloc, 1, crucible::TensorMeta{});
        auto scalars = frame.array(alloc, 1, int64_t{0});
        const auto stored_scalars = crucible::TraceEntry::set_scalar_args(frame, op, scalars);
        const auto stored_inputs = crucible::TraceEntry::set_inputs(frame, op, metas, sources, slot_ids);
        const auto stored_outputs = crucible::TraceEntry::set_outputs(frame, op, metas, sources, slot_ids);
        crucible::TraceEntry::require_each_run(stored_scalars, stored_inputs, stored_outputs);
    });
    return 0;
}
