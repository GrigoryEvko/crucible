// The compile-time checks of crucible/ReplayEngine.h.

#include <crucible/ReplayEngine.h>
#include <foundation/core/LendTable.h>

namespace crucible {

// The guard values, the cyclic cursor and the matched op take the first 48
// bytes, and the count of the ops and its pad take the last 8.  The engine
// keeps no View of the pool.
static_assert(sizeof(ReplayEngine) == 56, "ReplayEngine: 16 guard + 24 cursor + 8 matched + 4 count + 4 pad = 56");

// Only the context builds an engine: no code outside it constructs one, and no
// copy of bytes makes one.
static_assert(!std::is_default_constructible_v<ReplayEngine>);
static_assert(!std::is_copy_constructible_v<ReplayEngine> && !std::is_move_constructible_v<ReplayEngine>);
static_assert(!std::is_trivially_copyable_v<ReplayEngine> && !std::is_implicit_lifetime_v<ReplayEngine>);

// A view must not outlive the frame that minted it, so storing one in a field
// would let it escape.
static_assert(::fixy::no_scoped_view_field_check<ReplayEngine>());

// A step is eight trivially copyable bytes, so an advance gives it back in
// one register.  Only the engine makes a step: it has no public constructor
// apart from the copy and the move.  It holds no borrow, so a body of the
// compiled scope gives it back.
static_assert(sizeof(ReplayStep) == 8 && std::is_trivially_copyable_v<ReplayStep>);
static_assert(!std::is_default_constructible_v<ReplayStep>);
static_assert(!std::is_constructible_v<ReplayStep, ReplayStatus, OpIndex>);
static_assert(::foundation::core::HoldsNoBorrow<ReplayStep>);

// The step of a matched op has the same eight bytes and the same doors: only
// a step that matched and the result of a dispatch make one.
static_assert(sizeof(MatchedStep) == 8 && std::is_trivially_copyable_v<MatchedStep>);
static_assert(!std::is_default_constructible_v<MatchedStep>);
static_assert(!std::is_constructible_v<MatchedStep, ReplayStatus, OpIndex>);
static_assert(::foundation::core::HoldsNoBorrow<MatchedStep>);

// The proof of a matched op: only the engine makes one.  It is a borrow of
// the region, so no body of a compiled scope gives it back.  Its copy is
// trivial, so its Option is a plain Option that a loop reads.
static_assert(!std::is_default_constructible_v<MatchedOp>);
static_assert(!std::is_constructible_v<MatchedOp, ::fixy::Ref<const TraceEntry>>);
static_assert(std::is_trivially_copy_constructible_v<MatchedOp> && sizeof(MatchedOp) == 8);
static_assert(!::foundation::core::HoldsNoBorrow<MatchedOp>);
static_assert(requires(::fixy::Option<MatchedOp> const& proof) {
    proof.begin();
    proof.end();
});

// The lend row of the engine (foundation/core/LendTable.h).  The engine owns
// no storage: the entry of the matched op and the addresses that it gives out
// of a call are borrows of the region of the lease of its context and of the
// pool.  No door of the engine frees them: reset takes the cursor back, and only
// the lease change of the context binds or clears the engine.  So the row of the
// context holds the step of these borrows, as the row of a store does for a
// Link.
template <class Engine>
concept GivesMatchedEntry = requires(Engine const& engine) { engine.last_matched_op(); };
static_assert(!::foundation::core::GivesBorrowOut<ReplayEngine> && GivesMatchedEntry<ReplayEngine>);
static_assert(::foundation::core::holds_row<ReplayEngine>(::foundation::core::LendClass::gives_out,
                                                          ::foundation::core::StorageMark::bare,
                                                          ::foundation::core::LendStep::flow_kind,
                                                          ::foundation::core::LendRule::agrees));

}  // namespace crucible
