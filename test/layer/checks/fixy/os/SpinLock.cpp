// The compile-time checks of fixy/os/SpinLock.h.

#include <fixy/os/SpinLock.h>

#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <atomic>
#include <cstdint>

namespace fixy::spin {

static_assert(alignof(UnwitnessedSpinLock) >= 64 && alignof(UnwitnessedBlockingLock) >= 64,
              "a lock must be cache-line-aligned to prevent false sharing across embedded array slots and "
              "adjacent struct members");
static_assert(sizeof(UnwitnessedSpinLock) >= 64 && sizeof(UnwitnessedBlockingLock) >= 64,
              "a lock occupies a full cache line; trailing padding is intentional — adjacent locks in an array "
              "must land on distinct lines");
// The spin lock stores a std::atomic_flag, the one type [atomics.flag]
// guarantees lock-free on every conforming implementation.  The blocking
// lock waits on its word, so the word must be a real atomic and not a
// library mutex in disguise.
static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
              "the blocking lock's state word must be lock-free on this target");

// The probe tag must be a complete empty struct. An incomplete type is not
// introspectable by is_empty_v, so PermissionTag cannot be satisfied.
namespace gate_size_probe_ {
struct SizeProbe {};
inline constexpr ::fixy::GateLevel kSizeLevel{1};
}  // namespace gate_size_probe_

static_assert(alignof(SpinLock<gate_size_probe_::SizeProbe, gate_size_probe_::kSizeLevel>)
                      == alignof(UnwitnessedSpinLock)
                  && alignof(BlockingLock<gate_size_probe_::SizeProbe, gate_size_probe_::kSizeLevel>)
                         == alignof(UnwitnessedBlockingLock),
              "fixy::spin::Gate must inherit substrate alignment (64 bytes). A cross-thread gate relies on "
              "cache-line isolation to stay clear of false sharing.");
static_assert(sizeof(SpinLock<gate_size_probe_::SizeProbe, gate_size_probe_::kSizeLevel>) == sizeof(UnwitnessedSpinLock)
                  && sizeof(BlockingLock<gate_size_probe_::SizeProbe, gate_size_probe_::kSizeLevel>)
                         == sizeof(UnwitnessedBlockingLock),
              "fixy::spin::Gate must be zero-overhead over the substrate — the Tag and the level are phantom and "
              "must EBO-collapse to zero bytes.");

// The key of a bare lock is an empty class, so each bare lock stays one line
// and a hold stays one reference.
static_assert(std::is_empty_v<UnwitnessedSpinLock::key_type> && std::is_empty_v<UnwitnessedBlockingLock::key_type>);
static_assert(sizeof(UnwitnessedSpinLock) == 64 && sizeof(UnwitnessedBlockingLock) == 64);
static_assert(sizeof(LockHold<UnwitnessedSpinLock>) == sizeof(void*)
              && sizeof(LockHold<UnwitnessedBlockingLock>) == sizeof(void*));

}  // namespace fixy::spin

namespace fixy::spin::detail::gate_self_test {

struct ProbeTag {};
inline constexpr ::fixy::GateLevel kProbeLevel{1};
inline constexpr ::fixy::GateLevel kDeeperLevel{2};

static_assert(std::is_same_v<SpinLock<ProbeTag, kProbeLevel>::substrate_t, UnwitnessedSpinLock>
                  && std::is_same_v<BlockingLock<ProbeTag, kProbeLevel>::substrate_t, UnwitnessedBlockingLock>,
              "each gate must embed the bare lock of its strategy — substrate drift would break the alignas(64) "
              "and acquire/release contract.");

static_assert(SpinLock<ProbeTag, kProbeLevel>::cache_tier == cache_tier_t::Hot
                  && BlockingLock<ProbeTag, kProbeLevel>::cache_tier == cache_tier_t::Cold,
              "a spin gate is Hot and a blocking gate is Cold.  The annotation is how a gate is located.");

static_assert(std::is_same_v<SpinLock<ProbeTag, kProbeLevel>::tag_type, ProbeTag>);

// The levels of the fixy layer are levels, and each one is above each level
// of the product (crucible) and below each level of foundation.
static_assert(IsGateLevel<::fixy::GateLevel>);
static_assert(::foundation::effects::GateLevelBelow<::fixy::GateLevel{255}, ::foundation::GateLevel{0}>
              && !::foundation::effects::GateLevelBelow<::foundation::GateLevel{0}, ::fixy::GateLevel{255}>);

// The kernel split of design note 2, read off the lattice.
static_assert(waits_in_kernel(WaitStrategy::Block) && waits_in_kernel(WaitStrategy::Park)
              && waits_in_kernel(WaitStrategy::AcquireWait));
static_assert(!waits_in_kernel(WaitStrategy::UmwaitC01) && !waits_in_kernel(WaitStrategy::BoundedSpin)
              && !waits_in_kernel(WaitStrategy::SpinPause));

// Neither a gate nor a hold of a bare lock can be copied or moved.
static_assert(!std::is_copy_constructible_v<SpinLock<ProbeTag, kProbeLevel>>
              && !std::is_move_constructible_v<SpinLock<ProbeTag, kProbeLevel>>);
static_assert(!std::is_copy_constructible_v<BlockingLock<ProbeTag, kProbeLevel>>
              && !std::is_move_constructible_v<BlockingLock<ProbeTag, kProbeLevel>>);
static_assert(!std::is_copy_constructible_v<LockHold<UnwitnessedBlockingLock>>
              && !std::is_move_constructible_v<LockHold<UnwitnessedBlockingLock>>
              && !std::is_constructible_v<LockHold<UnwitnessedBlockingLock>, UnwitnessedBlockingLock&>);
static_assert(!std::is_copy_constructible_v<UnwitnessedSpinLock> && !std::is_move_constructible_v<UnwitnessedSpinLock>);
static_assert(!std::is_copy_constructible_v<UnwitnessedBlockingLock>
              && !std::is_move_constructible_v<UnwitnessedBlockingLock>);

// Design note 2 as cells: each clause admits the contexts its wait allows
// and refuses the rest.  The contexts are built here, the way the sibling
// os headers build theirs.
using SpinnerCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Div>>;
using ForegroundCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test>>;
using BackgroundCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using BackgroundSpinCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Div>>;
using BackgroundBlockCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

static_assert(CtxMayAcquire<SpinnerCtx, WaitStrategy::BoundedSpin>,
              "a context that owns Div and neither IO nor Block must be able to spin on a gate.");
static_assert(!CtxMayAcquire<ForegroundCtx, WaitStrategy::BoundedSpin>,
              "a context without Div must NOT spin on a gate: the wait has no exit until the release, and the hot "
              "path owns no Div.");
static_assert(CtxMayAcquire<BackgroundSpinCtx, WaitStrategy::BoundedSpin>,
              "a context that owns Bg and Alloc may spin when it owns Div: an allocation inside the section is no "
              "system call and no sleep.");
static_assert(!CtxMayAcquire<BackgroundCtx, WaitStrategy::BoundedSpin>,
              "a background context without Div must NOT spin on a gate.");
static_assert(CtxMayAcquire<BackgroundBlockCtx, WaitStrategy::AcquireWait>,
              "a context that owns Block may sleep on a blocking gate: that is the shape background work has.");
static_assert(!CtxMayAcquire<BackgroundCtx, WaitStrategy::AcquireWait>,
              "a context without Block must NOT sleep on a blocking gate: the wait is a block.");
static_assert(!CtxMayAcquire<ForegroundCtx, WaitStrategy::AcquireWait>,
              "a foreground context owns no Block, so it cannot wait on a blocking gate.");
static_assert(!CtxMayAcquire<int, WaitStrategy::BoundedSpin> && !CtxMayAcquire<int, WaitStrategy::AcquireWait>,
              "a non-context must not pass for one.");

// An init context that owns IO and a test runner that owns Block may not
// spin, even with Div, and each may take the blocking gate when it owns
// Block.  A context that owns Alloc and Div may spin.
using InitIoDivShape =
    eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Div>>;
using AllocDivShape = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::Div>>;
using TestRunnerShape = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO,
                                                     eff::Effect::Block, eff::Effect::Div, eff::Effect::Nondet>>;
static_assert(!CtxMayAcquire<InitIoDivShape, WaitStrategy::BoundedSpin>,
              "a context that owns IO must NOT spin: the holder could make a system call inside the section.");
static_assert(CtxMayAcquire<AllocDivShape, WaitStrategy::BoundedSpin>,
              "a context that owns Alloc and Div may spin: an allocation is no system call and no sleep.");
static_assert(!CtxMayAcquire<TestRunnerShape, WaitStrategy::BoundedSpin>
              && CtxMayAcquire<TestRunnerShape, WaitStrategy::AcquireWait>);

// A Locked (design note 7) holds the bare lock of its strategy on its own
// line, and then its data.  It does not copy or move.  A body that gives a
// plain value passes, and a body that gives the lent reference does not.
struct LockedData {
    std::uint64_t count = 0;
};
static_assert(alignof(SpinLocked<LockedData, ProbeTag, kProbeLevel>) == 64
              && alignof(BlockingLocked<LockedData, ProbeTag, kProbeLevel>) == 64);
static_assert(sizeof(BlockingLocked<LockedData, ProbeTag, kProbeLevel>) == 128,
              "the lock word fills one line, and the data starts the next line");
static_assert(!std::is_copy_constructible_v<BlockingLocked<LockedData, ProbeTag, kProbeLevel>>
              && !std::is_move_constructible_v<BlockingLocked<LockedData, ProbeTag, kProbeLevel>>);
static_assert(SpinLocked<LockedData, ProbeTag, kProbeLevel>::cache_tier == cache_tier_t::Hot
              && BlockingLocked<LockedData, ProbeTag, kProbeLevel>::cache_tier == cache_tier_t::Cold);

// The order of design note 8.  A context that holds no gate may take each
// level.  A held context takes only a deeper level: not the level it holds,
// and not a lower one.  The context of a gate door is the context of the
// caller with the level of the gate.
using HeldProbe = LockedCtx<BackgroundBlockCtx, kProbeLevel>;
static_assert(
    std::is_same_v<HeldProbe, eff::Ctx<eff::ctx_cap::Held<eff::Bg, kProbeLevel>, BackgroundBlockCtx::row_type>>);
static_assert(CtxMayTake<BackgroundBlockCtx, WaitStrategy::AcquireWait, kProbeLevel>
              && CtxMayTake<HeldProbe, WaitStrategy::AcquireWait, kDeeperLevel>);
static_assert(!CtxMayTake<HeldProbe, WaitStrategy::AcquireWait, kProbeLevel>
              && CtxTakesOutOfOrder<HeldProbe, WaitStrategy::AcquireWait, kProbeLevel>);
static_assert(!CtxMayTake<LockedCtx<HeldProbe, kDeeperLevel>, WaitStrategy::AcquireWait, kProbeLevel>
              && CtxTakesOutOfOrder<LockedCtx<HeldProbe, kDeeperLevel>, WaitStrategy::AcquireWait, kProbeLevel>);
static_assert(!CtxTakesOutOfOrder<BackgroundBlockCtx, WaitStrategy::AcquireWait, kProbeLevel>
              && !CtxTakesOutOfOrder<BackgroundCtx, WaitStrategy::AcquireWait, kProbeLevel>);

// The two forms of a body: the held context and the data, or the data alone.
// A body that reaches a context that can take a gate binds to the context
// twin, and a body that reaches a context narrowed to a row with no Block and
// no Div passes.
struct TakesHeld {
    std::uint64_t operator()(HeldProbe const& /*held*/, LockedData& data) const noexcept { return data.count; }
};
struct TakesData {
    std::uint64_t operator()(LockedData& data) const noexcept { return data.count; }
};
struct KeepsContext {
    BackgroundBlockCtx const& ctx;
    void operator()(LockedData& data) const noexcept { static_cast<void>(data); }
};
struct KeepsNarrowContext {
    BackgroundCtx const& ctx;
    void operator()(LockedData& data) const noexcept { static_cast<void>(data); }
};
struct KeepsHeldContext {
    HeldProbe const& held;
    void operator()(LockedData& data) const noexcept { static_cast<void>(data); }
};
static_assert(
    std::is_same_v<detail::gate_body_args_t<TakesHeld, HeldProbe, LockedData>,
                   detail::BodyArgs<HeldProbe const&, LockedData&>>
    && std::is_same_v<detail::gate_body_args_t<TakesData, HeldProbe, LockedData>, detail::BodyArgs<LockedData&>>);
static_assert(GateBody<TakesHeld, detail::BodyArgs<HeldProbe const&, LockedData&>>
              && GateBody<TakesData, detail::BodyArgs<LockedData&>>);
static_assert(ReachesNoGateContext<KeepsNarrowContext> && !ReachesNoGateContext<KeepsContext>
              && !ReachesNoGateContext<KeepsHeldContext>);
static_assert(!GateBody<KeepsContext, detail::BodyArgs<LockedData&>>
              && GateContextBody<KeepsContext, detail::BodyArgs<LockedData&>>
              && GateBody<KeepsNarrowContext, detail::BodyArgs<LockedData&>>);
// A source by value builds a context of any row, so it is a hit too, and an
// erased object hides what it names.
struct KeepsSource {
    eff::Bg source;
};
struct KeepsErased {
    ::foundation::core::ErasedAddress erased;
};
static_assert(!ReachesNoGateContext<KeepsSource> && !ReachesNoGateContext<KeepsErased>);
static_assert(ReachesNoGateContext<LockedData> && ReachesNoGateContext<LockHold<UnwitnessedBlockingLock>>);

// The door with no context of a Locked has one friend: the owner that the
// mark of the tag names.  A tag that names a class with no mark, and a tag
// with no owner, name no friend.
struct MarkedOwner final {};
struct MarkedTag final {
    using start_or_end_owner = StartOrEndOwner<MarkedOwner>;
};
struct UnmarkedTag final {
    using start_or_end_owner = MarkedOwner;
};
static_assert(std::is_same_v<detail::start_or_end_owner<MarkedTag>::type, MarkedOwner>);
static_assert(std::is_same_v<detail::start_or_end_owner<UnmarkedTag>::type, detail::NoStartOrEndOwner>
              && std::is_same_v<detail::start_or_end_owner<ProbeTag>::type, detail::NoStartOrEndOwner>);
struct GivesCount {
    std::uint64_t operator()(LockedData const& data) const noexcept { return data.count; }
};
struct GivesData {
    LockedData& operator()(LockedData& data) const noexcept { return data; }
};
static_assert(LockedBody<GivesCount, LockedData const> && LockedBody<GivesCount, LockedData>);
// A lock lends no data that can keep a borrow of a local of the body, and it lends
// such data as const (LentElement of foundation/core/CaptureStore.h).
struct KeepsNote final {
    ::foundation::core::View<int const> note{};
};
struct TakesEach final {
    void operator()(auto&) const noexcept {}
};
static_assert(!LockedBody<TakesEach, KeepsNote> && LockedStoringBody<TakesEach, KeepsNote>);
static_assert(LockedBody<TakesEach, KeepsNote const> && !LockedStoringBody<TakesEach, LockedData>);
static_assert(!GateBody<TakesEach, detail::BodyArgs<KeepsNote&>>
              && GateStoringBody<TakesEach, detail::BodyArgs<KeepsNote&>>);
static_assert(GateBody<TakesEach, detail::BodyArgs<KeepsNote const&>>);
static_assert(!LockedBody<GivesData, LockedData> && LockedBorrowGivingBody<GivesData, LockedData>);

// A body that copies the data into a variable of the caller passes.  A body
// that keeps a Ref of the data in a variable of the caller binds to the store
// twin: the Ref would name the data after the unlock, in a data race with the
// next holder (StoresNoBorrowOutside of foundation/core/CaptureStore.h).
struct LockedBrand final {};
struct CopiesCount {
    std::uint64_t& copied;
    void operator()(LockedData& data) const noexcept { copied = data.count; }
};
struct KeepsData {
    ::foundation::core::Option<::foundation::core::Ref<LockedData, LockedBrand>>& kept;
    void operator()(LockedData& data) const noexcept { static_cast<void>(data); }
};
static_assert(LockedBody<CopiesCount, LockedData> && !LockedStoringBody<CopiesCount, LockedData>);
static_assert(!LockedBody<KeepsData, LockedData> && LockedStoringBody<KeepsData, LockedData>
              && !LockedBorrowGivingBody<KeepsData, LockedData>);

// Some claims about this header cannot be written here.  An access failure
// inside a requires-expression is a hard error in GCC 16 rather than a
// substitution failure, so `!requires { gate.lock(); }` does not compile
// even when the answer is the one wanted.  A refusal of a call of a door is
// a fixture too, so that the fixture shows the reason.  The claims are
// carried by negative-compile fixtures instead:
//
//   neg_spin_lock_door_is_private       — gate.lock() from outside
//   neg_spin_try_lock_door_is_private   — gate.try_lock() from outside
//   neg_spin_unlock_door_is_private     — gate.unlock() from outside
//   neg_spin_gate_under_bg_ctx          — a Bg context at the spin gate
//   neg_spin_gate_under_init_ctx        — a cold init context at the spin
//                                         gate
//   neg_spin_gate_without_permission    — a door of a gate with no
//                                         Permission at all
//   neg_blocking_gate_without_block     — a context without Block at the
//                                         blocking gate
//   neg_blocking_gate_without_permission — a door of a blocking gate with no
//                                         Permission at all
//   neg_locked_read_with_no_guard       — a read of the data of a Locked
//                                         with no door
//   neg_locked_body_gives_the_data_out  — a body that gives the lent
//                                         reference out
//   neg_locked_start_or_end_door_of_another_class
//                                       — the door with no context from a
//                                         class that the tag does not name
//   neg_locked_bare_lock_door_is_private
//                                       — a bare lock taken by hand
//   neg_locked_guard_form_is_gone       — a guard of a Locked
//   neg_locked_with_no_level            — a Locked with no level
//   neg_locked_takes_a_lower_level      — a body that holds level 2 takes
//                                         level 1
//   neg_locked_takes_the_gate_it_holds  — a body takes the gate it holds
//   neg_locked_two_objects_of_one_gate_type
//                                       — a body of one object takes a
//                                         second object of its type
//   neg_locked_base_gate_takes_a_product_gate
//                                       — a body of a gate of fixy takes a
//                                         gate of the product
//   neg_locked_body_captures_the_outer_context
//                                       — a body takes the next gate with the
//                                         context of the caller
//   neg_locked_data_holds_a_context     — a Locked of data that holds a
//                                         context
//   neg_spin_gate_takes_a_lower_level   — a body of a Gate that holds level 2
//                                         takes a Gate of level 1

}  // namespace fixy::spin::detail::gate_self_test
