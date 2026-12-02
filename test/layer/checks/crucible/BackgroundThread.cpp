// The compile-time checks of crucible/BackgroundThread.h.

#include <crucible/BackgroundThread.h>

#include <foundation/Transfer.h>
#include <foundation/core/LendTable.h>

#include <type_traits>

namespace crucible {

namespace {

// The brand of a handle that no frame gives.
struct ProbeScope final {};

using ProbeStopped = BackgroundThread::Stopped<ProbeScope>;
using ProbeRunning = BackgroundThread::Running<ProbeScope>;

// True when the proof of a stage is empty and no code outside the class makes
// one: it has no public default constructor, no copy and no move.  It is not
// trivially copyable, so no bit_cast makes one, and not implicit-lifetime, so
// no lifetime start over bytes makes one.
template <class Proof>
[[nodiscard]] consteval bool is_sealed_stage_proof() noexcept {
    return std::is_empty_v<Proof> && !std::is_default_constructible_v<Proof> && !std::is_copy_constructible_v<Proof>
        && !std::is_move_constructible_v<Proof> && !std::is_trivially_copyable_v<Proof>
        && !std::is_implicit_lifetime_v<Proof>;
}

}  // namespace

// The proof of each stage of the pipeline (BackgroundThread::StageProof).
static_assert(is_sealed_stage_proof<BackgroundThread::DrainStage>()
              && is_sealed_stage_proof<BackgroundThread::DetectStage>()
              && is_sealed_stage_proof<BackgroundThread::BuildStage>()
              && is_sealed_stage_proof<BackgroundThread::PublishStage>());

// The pipeline thread captures this, and a BackgroundThread with no region
// callback holds a Ref of its own member ignore_regions_.  A copy or a move
// would leave the two behind, so a BackgroundThread has no copy and no move.
static_assert(!__is_constructible(BackgroundThread, BackgroundThread const&)
              && !__is_constructible(BackgroundThread, BackgroundThread&&));
static_assert(!__is_assignable(BackgroundThread&, BackgroundThread const&)
              && !__is_assignable(BackgroundThread&, BackgroundThread&&));

// Each BackgroundThread holds the consumer side of a trace ring and of a
// metadata log from its construction, so no constructor builds one with no
// side, and the stages read the two with no test.  Its constructor takes the
// key of the frame door and of the holder, so no code makes a thread with no
// handle, and no code outside them builds a key.
static_assert(__is_constructible(BackgroundThread, BackgroundThreadKey const&, ::foundation::effects::Alloc,
                                 BackgroundThread::TraceRingSide&, BackgroundThread::MetaLogSide&,
                                 BackgroundThread::Setup const&));
static_assert(!__is_constructible(BackgroundThread, BackgroundThreadKey const&, ::foundation::effects::Alloc,
                                  BackgroundThread::Setup const&));
static_assert(!__is_constructible(BackgroundThread, ::foundation::effects::Alloc, BackgroundThread::TraceRingSide&,
                                  BackgroundThread::MetaLogSide&, BackgroundThread::Setup const&));
static_assert(!__is_constructible(BackgroundThreadKey)
              && !__is_constructible(BackgroundThreadKey, BackgroundThreadKey const&)
              && !__is_trivially_copyable(BackgroundThreadKey));

// Each thread has one handle.  A handle moves and does not copy, and an
// assignment would lose one.  It stays on the thread of its frame, and no two
// threads read it.
static_assert(__is_constructible(ProbeStopped, ProbeStopped&&)
              && !__is_constructible(ProbeStopped, ProbeStopped const&));
static_assert(__is_constructible(ProbeRunning, ProbeRunning&&)
              && !__is_constructible(ProbeRunning, ProbeRunning const&));
static_assert(!__is_assignable(ProbeStopped&, ProbeStopped&&) && !__is_assignable(ProbeRunning&, ProbeRunning&&));
static_assert(!__is_constructible(ProbeStopped, BackgroundThread&)
              && !__is_constructible(ProbeRunning, BackgroundThread&));
static_assert(!::foundation::transfer::Sendable<ProbeStopped> && !::foundation::transfer::Shareable<ProbeStopped>);
static_assert(!::foundation::transfer::Sendable<ProbeRunning> && !::foundation::transfer::Shareable<ProbeRunning>);

// The holder keeps the one handle of its thread, so it does not move, and no
// two threads share it.  Each other thread has the thread itself as const.
static_assert(!__is_constructible(StartedBackgroundThread, StartedBackgroundThread&&)
              && !__is_constructible(StartedBackgroundThread, StartedBackgroundThread const&));
static_assert(!::foundation::transfer::Shareable<StartedBackgroundThread>);
static_assert(::foundation::transfer::Shareable<BackgroundThread>);

// The class states synchronized{}.  Each door that writes plain state takes the
// proof of a stage, or it is a door of a handle or of the holder, so the check
// of the statement finds no door with no proof (foundation/Transfer.h).
static_assert(::foundation::transfer::Synchronized<BackgroundThread>);

// The publish stage and the readers of the totals use the cell of the count
// at the same time.  Each bump and each relaxed peek takes the proof of the
// publish stage, which no other thread holds.
static_assert(::foundation::transfer::Synchronized<BackgroundThread::TotalProcessedCell>);

// The move of the memory of a published region runs no code of a caller, so the
// region store counts no lend of a value.  The end of the parcel releases its
// arena, so the end of a region runs such code.
static_assert(!::foundation::core::MoveRunsCode<BackgroundThread::RegionMemory>
              && ::foundation::core::EndRunsCode<BackgroundThread::RegionMemory>);
static_assert(!::foundation::core::MoveRunsCode<BuiltRegion> && ::foundation::core::EndRunsCode<BuiltRegion>);
static_assert(!::foundation::core::MoveRunsCode<QueuedRegion> && !::foundation::core::EndRunsCode<QueuedRegion>);

// The lend row of the background thread (foundation/core/LendTable.h).  It
// gives a reference to the queue of the published regions out of a call, and
// the view of a job of its publish stage gives the link of a region of the
// store through keep_region, beside publish_region, whose sweep frees each
// region that no mark names.  A kept region stays only until a later write of
// the holders of the foreground does not name it, so the row is open, and the
// kind stale-borrow of the plugin holds the route.
template <class Thread>
concept GivesStoreParts = requires(Thread& thread, typename Thread::PublishStageView& view,
                                   BackgroundThread::PublishStage const& stage, BackgroundThread::RegionKey key) {
    thread.uncompiled_regions();
    view.uncompiled_regions();
    view.keep_region(stage, key);
};
static_assert(!::foundation::core::GivesBorrowOut<BackgroundThread> && GivesStoreParts<BackgroundThread>);
static_assert(::foundation::core::holds_row<BackgroundThread>(::foundation::core::LendClass::gives_out,
                                                              ::foundation::core::StorageMark::bare,
                                                              ::foundation::core::LendStep::flow_kind,
                                                              ::foundation::core::LendRule::open));

}  // namespace crucible
