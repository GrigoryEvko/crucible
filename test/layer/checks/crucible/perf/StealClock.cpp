// The compile-time checks of crucible/perf/StealClock.h.

#include <crucible/perf/StealClock.h>

namespace crucible::perf {

// The facade moves as a whole.  No assignment ends its kernel program early.
static_assert(__is_constructible(StealClock, StealClock&&) && !__is_assignable(StealClock&, StealClock&&));

// Block is the atom that decides this gate.  ColdInitCtx and BgCompileCtx
// both carry Alloc and IO, and the gate rejects both for the same missing
// atom.
static_assert(!CtxFitsStealClockMint<::fixy::ColdInitCtx>);
static_assert(!CtxFitsStealClockMint<::fixy::BgCompileCtx>);
static_assert(!CtxFitsStealClockMint<::fixy::BgDrainCtx>);
static_assert(!CtxFitsStealClockMint<::fixy::HotFgCtx>);
static_assert(CtxFitsStealClockMint<::fixy::InitLoadCtx>);
static_assert(CtxFitsStealClockMint<::fixy::BgLoadCtx>);
static_assert(CtxFitsStealClockMint<::fixy::TestRunnerCtx>);

// The context of the program is the wire layout of steal_clock.bpf.c: two
// words, the CPUs, the values and the states, with no gap.  The BTF test of
// the mirrors (test_bpf_mirror_btf) holds the name, the offset and the size of
// each member against the object itself.
static_assert(sizeof(StealClockArgs) == 8 + (4 + 8 + 1) * kStealClockMaxCpus);
static_assert(sizeof(StealState) == 1);

// A read gives no value of a CPU whose read is not whole.
static_assert(CoreSteal{.state = StealState::whole, .steal_ns = 7}.steal().is_ok());
static_assert(CoreSteal{.state = StealState::torn, .steal_ns = 7}.steal().is_err());
static_assert(CoreSteal{.state = StealState::not_read, .steal_ns = 7}.steal().is_err());
static_assert(CoreSteal{.state = StealState::no_cpu, .steal_ns = 7}.steal().is_err());

}  // namespace crucible::perf
