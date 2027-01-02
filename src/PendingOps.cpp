// The bodies of the held ops of crucible/BackgroundThread.h that no path of a plain op runs: the
// append of a tail, the cut of an iteration and the columns of a work (PendingOps).  The two makers
// of a message of the detect stage are here too, because they cut the held ops (DetectState).
//
// The unit holds the code of the three queues for these doors, so its compile runs beside the
// compile of the pipeline unit src/BackgroundThread.cpp.

#include <crucible/BackgroundThread.h>

#include <crucible/IterationDetector.h>
#include <crucible/ScalarTail.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <foundation/Lifetime.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible {

::fixy::Result<::fixy::Unit, ::fixy::AllocError> PendingOps::try_append_tail_(::foundation::effects::Alloc alloc,
                                                                              ScalarTail const& tail) noexcept {
    CRUCIBLE_TRY(placed, tails_.try_append(alloc, scalars_.end()));
    for (const TailIndex index : ::fixy::IndexRange<kScalarTailCapacity>{}) {
        if (index.raw() == tail.size()) break;
        CRUCIBLE_TRY(copied, scalars_.try_append(alloc, tail.value(index), tail.mark(index)));
        static_cast<void>(copied);
    }
    return placed;
}

::fixy::Result<PendingOps::FrontBlocks, ::fixy::AllocError>
PendingOps::try_take_front_blocks(PendingOps& self CRUCIBLE_LIFETIMEBOUND, ::foundation::effects::Alloc alloc,
                                  uint64_t count) noexcept {
    const uint64_t op = self.ops_.first() + count;
    const uint64_t tail = self.tail_position_(op);
    CRUCIBLE_TRY(ops, self.ops_.try_take_front_blocks(alloc, op));
    CRUCIBLE_TRY(tails, self.tails_.try_take_front_blocks(alloc, tail));
    CRUCIBLE_TRY(scalars, self.scalars_.try_take_front_blocks(alloc, self.scalar_position_(tail)));
    return FrontBlocks{std::move(ops), std::move(tails), std::move(scalars)};
}

PendingOps PendingOps::FrontBlocks::cut() && noexcept { return PendingOps{std::move(*this)}; }

// Each init reads the ops through a reference to const, and the end of a run
// drops the chunks whose rows stand in the result.  A run has the rows of one
// chunk, but the first row can lie inside a chunk, so the rows of a run lie in at
// most two chunks.  The scalars of the tails of a run can lie in more.  A drop
// keeps a chunk with free places after its last row, so the last chunk of each
// queue ends at the clear.
::fixy::Result<GatheredOps, ::fixy::AllocError> PendingOps::try_gather(::foundation::effects::Alloc alloc) noexcept {
    ::fixy::Result<GatheredOps, ::fixy::AllocError> gathered = try_fill_columns_(alloc);
    clear();
    return gathered;
}

::fixy::Result<GatheredOps, ::fixy::AllocError>
PendingOps::try_fill_columns_(::foundation::effects::Alloc alloc) noexcept {
    PendingOps const& held = *this;
    const uint64_t first = ops_.first();
    const uint64_t first_tail = tails_.first();
    CRUCIBLE_TRY(
        columns,
        ::fixy::try_mint_heap_columns_in_runs<CHUNK_ROWS>(
            alloc, ::fixy::ElementCount{ops_.size()},
            [&ops = ops_, first](size_t end) noexcept { ops.drop_before(first + end); },
            [&held, first](size_t index) noexcept -> TraceRing::Entry { return held.ops_.read<ENTRY>(first + index); },
            [&held, first](size_t index) noexcept -> MetaIndex {
                return held.ops_.read<RECORDS>(first + index).meta_start();
            },
            [&held, first](size_t index) noexcept -> ScopeHash { return held.ops_.read<SCOPE_HASH>(first + index); },
            [&held, first](size_t index) noexcept -> CallsiteHash {
                return held.ops_.read<CALLSITE_HASH>(first + index);
            },
            [&held, first](size_t index) noexcept -> OpDepth { return held.ops_.read<DEPTH>(first + index); },
            [&held, first, first_tail](size_t index) noexcept -> OpTail {
                const HeldTail tail = held.ops_.read<TAIL>(first + index);
                if (!tail.has_tail()) return OpTail{};
                return OpTail::at(count_tails_between(tail_ordinal_of(first_tail), tail.ordinal()));
            }));
    CRUCIBLE_TRY(
        tails,
        ::fixy::try_mint_heap_columns_in_runs<CHUNK_ROWS>(
            alloc, ::fixy::ElementCount{tails_.size()},
            [&ops = *this, first_tail](size_t end) noexcept { ops.drop_tails_before_(first_tail + end); },
            [&held, first_tail](size_t index) noexcept -> ScalarTail { return held.read_tail_(first_tail + index); }));
    return GatheredOps{.ops = std::move(columns), .tails = std::move(tails)};
}

::fixy::Result<::fixy::Box<BgBuildWork>, ::fixy::AllocError>
BackgroundThread::DetectState::try_make_commit_work(DetectStage const& stage, ::foundation::effects::Alloc alloc,
                                                    BgGraphCommit commit) const {
    MetaIndex const meta_floor = this->meta_floor(stage);
    return ::fixy::try_mint_box_built<BgBuildWork>(alloc, [commit, meta_floor, tail_floor = tail_cursor]() noexcept {
        return BgBuildWork{.commit_only = true,
                           .commit_count = commit.commit_count,
                           .looked_marks = commit.looked_marks,
                           .meta_floor = meta_floor,
                           .tail_floor = tail_floor};
    });
}

::fixy::Result<::fixy::Box<BgBuildWork>, ::fixy::AllocError>
BackgroundThread::DetectState::try_prepare_iteration_build_work(DetectStage const& stage,
                                                                ::foundation::effects::Alloc alloc,
                                                                StreamPoint reset_point, uint32_t ops_past,
                                                                BgGraphCommit in_front) {
    const uint32_t completed_len = count_rows_of_cut(stage, ops_past);
    // The bounds of a work (BgBuildWork::most_rows), one test for each iteration.
    CRUCIBLE_FATAL_INVARIANT(completed_len > 0 && completed_len <= BgBuildWork::most_rows.raw());
    pending_ops.drop_oldest(::fixy::saturating_sub(::fixy::saturating_sub(pending_ops.size(), uint64_t{ops_past}),
                                                   uint64_t{completed_len}));

    // The chunks of the oldest completed_len held ops and of their tails move
    // into the work.  The ops past the iteration begin the next one, and the
    // stage keeps them, in at most one new chunk of each queue.  The object
    // starts in the storage of the Box, and the cut moves no op before each block
    // of the work is there.
    FoldableNumericsHash const numerics = stream_numerics;
    // The exit of a forward leaves no op past the iteration.
    const IterationDetector::ForwardOwner forward =
        ops_past == 0 ? detector.last_forward() : IterationDetector::ForwardOwner{};
    // The floor of the marker in front: the oldest held op is the first op of the work.
    MetaIndex const floor = this->meta_floor(stage);
    // The floor behind the work: the first op after it, or the cursor when no op is left.
    MetaIndex const floor_behind =
        pending_ops.size() == completed_len ? meta_cursor : pending_ops.record_start(completed_len);
    CRUCIBLE_TRY(blocks, PendingOps::try_take_front_blocks(pending_ops, alloc, completed_len));
    return ::fixy::try_mint_box_built<BgBuildWork>(alloc, [&blocks, reset_point, numerics, forward, in_front, floor,
                                                           floor_behind, tail_floor = tail_cursor]() noexcept {
        return BgBuildWork{.commit_count = in_front.commit_count,
                           .looked_marks = in_front.looked_marks,
                           .reset_point = reset_point,
                           .numerics = numerics,
                           .meta_floor = floor,
                           .tail_floor = tail_floor,
                           .floor_behind = floor_behind,
                           .ops = std::move(blocks).cut(),
                           .forward = forward};
    });
}

}  // namespace crucible
