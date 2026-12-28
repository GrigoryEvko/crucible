// The compile-time checks of crucible/perf/Senses.h.

#include <crucible/perf/Senses.h>

namespace crucible::perf {

// A named Senses lends each of its facades, and a temporary one lends none,
// because the end of a Senses unmaps the memory of its facades.
template <class Owner>
concept LendsSenseHub = requires { std::declval<Owner>().sense_hub(); };
template <class Owner>
concept LendsSchedSwitch = requires { std::declval<Owner>().sched_switch(); };
template <class Owner>
concept LendsPmuSample = requires { std::declval<Owner>().pmu_sample(); };
template <class Owner>
concept LendsLockContention = requires { std::declval<Owner>().lock_contention(); };
template <class Owner>
concept LendsSyscallLatency = requires { std::declval<Owner>().syscall_latency(); };
template <class Owner>
concept LendsSchedTpBtf = requires { std::declval<Owner>().sched_tp_btf(); };
template <class Owner>
concept LendsSyscallTpBtf = requires { std::declval<Owner>().syscall_tp_btf(); };
template <class Owner>
concept LendsStealClock = requires { std::declval<Owner>().steal_clock(); };

static_assert(LendsSenseHub<Senses const&> && !LendsSenseHub<Senses>);
static_assert(LendsSchedSwitch<Senses const&> && !LendsSchedSwitch<Senses>);
static_assert(LendsPmuSample<Senses const&> && !LendsPmuSample<Senses>);
static_assert(LendsLockContention<Senses const&> && !LendsLockContention<Senses>);
static_assert(LendsSyscallLatency<Senses const&> && !LendsSyscallLatency<Senses>);
static_assert(LendsSchedTpBtf<Senses const&> && !LendsSchedTpBtf<Senses>);
static_assert(LendsSyscallTpBtf<Senses const&> && !LendsSyscallTpBtf<Senses>);
static_assert(LendsStealClock<Senses const&> && !LendsStealClock<Senses>);

}  // namespace crucible::perf
