#pragma once

// Decides whether a body runs inline or in parallel, at what factor, and in
// which order of the members.  The decision comes from the working set's size
// against the host's cache hierarchy and against the cost of a thread
// start, and from nothing else.  There is no per-item time estimate and
// no caller hint, because a hint of that kind cannot be checked and is
// wrong exactly when it hurts most.
//
// The commitment is that the rule never regresses.  A working set that
// fits a core's L2 is already hot in that core, so a second worker adds
// invalidation traffic and no bandwidth, and the rule keeps it
// sequential.  Past L2 the factor is still capped by what the memory
// hierarchy can stream.  A set that fits one L3 instance gets at most the
// cores that share one instance, the members nearest to the caller first.
// The L3 size is the size of one instance, not of a socket.  Beyond L3
// the memory feeds the work, the factor tracks how many L2-sized pieces the
// set divides into, and the members spread over the dies of the node of the
// caller, because each die reads the memory through a link of its own
// (fixy/concurrent/SpreadOrder.h).  The rule sees the size of a set and not the
// work for each byte, so it does not lower the factor to the count that fills
// the links: a body that computes much for each byte would lose by it.
//
// Its honest scope is the data side.  A caller that wants parallelism
// because the computation is expensive, over data that is cheap, is
// outside this rule and should dispatch directly: mint_permission_fork of
// fixy/concurrent/PermissionFork.h starts one thread for each child, whatever
// the bytes.
//
// The rejected alternative is per-call-site autotuning.  It needs
// persistent state at every site, regresses until it converges, and
// gives up determinism.
//
// The factor is a power of two or the cap of the L3 tier.  The cap is the
// count of the cores of a group, such as 6 or 12, and a ladder of powers of
// two alone would leave cores of such a group with no work.  Beyond L3 the
// cap rounds down to a power of two, so the rule under-spawns rather than
// over-spawns.  No caller rounds or masks a factor.
//
// Every cap comes from the count of CPUs the process may actually run
// on, not from the host's core count.  In a container those differ, and
// spawning to the host's count would leave the threads time-slicing on
// a fraction of that many CPUs, which is worse than staying sequential.
//
// This header is the one place the cache thresholds live.  The rule
// reads the probed sizes at run time.  fixy/concurrent/Spawn.h,
// fixy/concurrent/ParallelPointwise.h and fixy/concurrent/Pipeline.h ask
// the count door count_threads rather than compare sizes of their own.
//
// Design notes:
//
//  1. The working set is the saturated sum of the read and written bytes,
//     and budget_for_span saturates its product.  A wrapped size reads as
//     a small set, and the rule would keep a huge set sequential.
//
//  2. One boundary rule: a set fits a tier when it is no larger than the
//     capacity of the tier.  The rule and the dispatch choice of Pipeline
//     read the same boundary, so a set of exactly L2 bytes is
//     core-resident to both.
//
//  3. is_core_private_tier and is_core_resident name the one question the
//     callers ask, so no caller writes its own comparison.
//
//  4. Start cost.  A spawn of children and a loop of waiting parts start
//     and join one thread for each unit of the factor in each call.  The
//     cost of one unit, in the bytes that one core walks in the same time,
//     is HostFacts::thread_start_bytes.  A factor f then costs ws / f for
//     the work of each thread and f * thread_start_bytes for the units, and
//     one thread costs ws.  Of the powers of two below the cap of the tier and
//     the cap itself, the rule takes the factor with the least cost, and the
//     smaller factor of two with one cost.  A set whose work no factor of two
//     or more makes cheaper stays sequential.  With a start cost of zero the
//     cost falls with each factor, and the rule takes the cap of the tier.
//     host_facts(nondet) gives the measure kThreadStartBytes of this tree, and a
//     test gives a host of its own.  A spawn has a fixed count of children and
//     no factor to choose.  Its N children on C CPUs cost ws / min(N, C) for the
//     work, when the children share the bytes equally, and
//     N * thread_start_bytes for the starts.  They get their threads when that is
//     less than ws.  A loop of independent parts runs on the
//     seats of a PoolHost, which started one time, so a unit of its factor
//     costs the join of one worker of the pool and no start:
//     apply_pool_join_cost gives the facts with kPoolJoinBytes.

#include <fixy/concurrent/CallShape.h>
#include <fixy/handle/Once.h>
#include <fixy/os/HostProfile.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/SpinBudget.h>
#include <fixy/os/Topology.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/WaitBudget.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::concurrent {

// The bytes that the bodies of a call touch together.  The rule prices a walk
// over them, so it knows nothing of the time that a body computes for each byte.
// A body that computes long on few bytes, such as a sort or a small matrix
// product, is outside the rule, and its budget keeps it on the calling thread.
// The caller of such bodies starts their threads with mint_permission_fork.
struct WorkBudget {
    std::size_t read_bytes = 0;
    std::size_t write_bytes = 0;
    std::size_t item_count = 0;  // telemetry only: the rule does not read it

    // The bytes the work touches.  The sum saturates, because a wrapped
    // sum reads as a small set and would keep a huge one sequential.
    [[nodiscard]] constexpr std::size_t working_set_bytes() const noexcept {
        return ::foundation::core::saturating_add(read_bytes, write_bytes);
    }
};

enum class Tier : std::uint8_t {
    L1Resident = 0,
    L2Resident = 1,
    L3Resident = 2,
    DRAMBound = 3,
};

// The factor, and the order of the members that run it (MemberOrder of
// fixy/concurrent/CallShape.h).  A loop gives both to the call of its pool.
// The tier carries the reason of the decision, for a text.
struct ParallelismDecision {
    enum class Kind : std::uint8_t {
        Sequential = 0,
        Parallel = 1,
    };

    Kind kind = Kind::Sequential;
    std::size_t factor = 1;
    MemberOrder order = MemberOrder::near;
    Tier tier = Tier::L1Resident;

    [[nodiscard]] constexpr bool is_parallel() const noexcept { return kind == Kind::Parallel; }
};

// A set in L1 or in L2 is in the private cache of one core.
[[nodiscard]] constexpr bool is_core_private_tier(Tier tier) noexcept {
    return tier == Tier::L1Resident || tier == Tier::L2Resident;
}

namespace parallelism_rule_detail {

// The most threads of a set beyond L3, and of the parts that wait on each
// other, which start one thread each (WaitingParts of
// fixy/concurrent/Spawn.h).  The factor of a set that fits one L3 instance has
// the count of the cores of the group as its cap, and the cost of the joins.
inline constexpr std::size_t kMaxFactor = 16;

// The cost of the start and the join of one thread, in the bytes that one core
// walks in the same time (the start cost).  It prices the units that start a
// thread: a child of a spawn and a waiting part.  A loop of independent parts
// runs on a pool, and kPoolJoinBytes prices its units.
//
// bench/bench_spawn_arm.cpp measures the value.  It is the one at which a spawn
// changes from the calling thread to threads where the threads get faster.  The
// records 20261228T201607-bench_spawn_arm-4842 and
// 20261228T201642-bench_spawn_arm-c968 come from d9b79e666f and from 5 CPUs that
// the kernel balances, on a virtual machine on EPYC 9655.  By p50:
//   2 children  At 9 MiB the threads are slower by 1.8 to 4.9 %, and at 10 MiB
//               the calling thread is slower by 1.9 to 5.9 %.  So the value is
//               2.25 to 2.5 MiB.
//   4 children  At 11 MiB the threads are slower by 2.4 to 10.8 %.  At 12 MiB the
//               calling thread is slower by 0.9 to 2.4 %, less than the spread
//               of the threads.  So the value is 2.06 to 2.25 MiB.
// 2.25 MiB meets both.  With it the rule takes the faster arm at 9 of the 10
// sizes, and at 12 MiB with 4 children it stays on the calling thread, which is
// the slower arm there.  The records are usable and not valid.  They mark 4
// children at 24 MiB on the calling thread, and the second one also marks 4
// children at 9 MiB on threads.  The two arms of these rows are 28 % and more
// apart, so the rows do not decide the value.
//
// The value belongs to such a host and to threads that each spawn starts.  Threads
// that stay parked between two spawns cost less, and the value falls with them.
inline constexpr std::size_t kThreadStartBytes = std::size_t{9} << 18;

// The cost of one worker of a PoolHost in a loop of independent parts, in the
// bytes that one core walks in the same time (the start cost).  The seats
// started one time, so a unit costs the wake, the steals and the join of one
// worker.  The rows of the host of bench/bench_worker_pool.cpp on the fenced
// cores of luks-a, on 2026-12-17: an empty loop of 1024 grains through one
// host.run takes 1.93 to 2.10 us at p50 with 2 threads and 3.97 to 4.02 us
// with 4 threads, so about 1.03 us for each thread.  One core walks 39.8 bytes
// in a ns there: the raw loop of the add of bench/bench_parallel_pointwise.cpp
// over 12 MiB in L3 takes 314 to 316 us.  The product is 41.0 kB, which is 40 KiB.
inline constexpr std::size_t kPoolJoinBytes = std::size_t{40} << 10;

// The largest set whose threads begin near their starter, in eighths of one L3 instance
// (order_starts_for).  4, 8 and 16 threads sum an array that their starter wrote, on a host
// with 16 MiB in each L3 instance.  The start near the starter and the start anywhere ran in
// turns, beside other work on a third of the CPUs.  The medians of 5 and of 8 turns:
//   1 to 14 MiB  The near start takes 13 to 35 % less time with each count of threads.
//   16 MiB       It takes between 11 % less and 18 % more, and the ranges overlap.
// So 14 of 16 MiB is the largest set with a measured gain.
inline constexpr std::size_t kNearStartEighths = 7;

// Rounds down, so a request between two ladder entries under-spawns.
[[nodiscard]] constexpr std::size_t round_to_factor_ladder(std::size_t want) noexcept {
    if (want >= 16) return 16;
    if (want >= 8) return 8;
    if (want >= 4) return 4;
    if (want >= 2) return 2;
    return 1;
}

}  // namespace parallelism_rule_detail

// The facts of a host that the rule reads.  recommend and classify read them
// from the cell that load_host_facts fills.  A test gives a host of its own, such as a
// host of one CPU, to recommend_for and classify_for.
struct HostFacts {
    std::size_t l1d_bytes = 0;
    std::size_t l2_bytes = 0;
    std::size_t l3_bytes = 0;
    // The CPUs of the process, which a launcher mask or a cpuset can make
    // fewer than the CPUs of the host.  A CPU quota does not.
    std::size_t process_cpus = 1;
    // The cores of the largest L3 group, which count two trusted SMT siblings
    // as one (largest_l3_group_cores of fixy/os/MachineModel.h).  The topology
    // keeps the count of the CPUs of the process and not their mask.  So a
    // process on both CPUs of some cores can read more cores here than it has.
    // The members of its pool, one for each trusted core, bound each loop.
    std::size_t largest_l3_group_cores = 1;
    std::size_t numa_nodes = 1;
    // The cost of the start and the join of one thread, in the bytes that one
    // core walks in the same time (the start cost).  Zero gives the factor of
    // the tier alone.
    std::size_t thread_start_bytes = 0;
};

// The facts of the host for a loop whose units run on the workers of a
// PoolHost (the start cost): each unit costs the join of one worker of the
// pool, kPoolJoinBytes, in place of the start of a thread.
[[nodiscard]] constexpr HostFacts apply_pool_join_cost(HostFacts host) noexcept {
    host.thread_start_bytes = parallelism_rule_detail::kPoolJoinBytes;
    return host;
}

namespace parallelism_rule_detail {

// The facts of the host before the load: the fallback figures of the
// topology of fixy/os/Topology.h, and one CPU.  Each decision on one CPU is
// sequential, and a parallel door gives the same bits for each count of
// threads.  So the facts before the load change the speed of a door, and
// never its result.
inline constexpr HostFacts kFallbackHostFacts{
    .l1d_bytes = ::fixy::topology::Topology::kFallbackL1d,
    .l2_bytes = ::fixy::topology::Topology::kFallbackL2,
    .l3_bytes = ::fixy::topology::Topology::kFallbackL3,
    .process_cpus = 1,
    .largest_l3_group_cores = 1,
    .numa_nodes = 1,
    .thread_start_bytes = kThreadStartBytes,
};

// The topology of the host, which ParallelismRule::load_host_facts probes one
// time for the process.  The cell is one object for the process
// (CRUCIBLE_PROCESS_WIDE), so each library reads the probe of the first load.
// The gate of the Lazy publishes the topology with a release store, and each
// read of the facts takes an acquire load of the gate and no lock.  Two loads
// that race give one probe: the second load waits for the end of the first.
// The topology lives until the end of the process (ProcessLazy), so no unit
// registers its end with the C library.
CRUCIBLE_PROCESS_WIDE inline constinit ::fixy::handle::ProcessLazy<::fixy::topology::Topology> host_topology{};

// The facts of the topology and of the profile of the two cells, which the load
// computes one time after both, so a read of the facts is one load and a copy,
// with no walk of the L3 groups.  The profile gives the trust in the SMT level,
// and the count of the cores of a group reads it.  The cell is one object for
// the process, as the cell of the topology is.  A read before the end of the
// load gives the fallback facts.
CRUCIBLE_PROCESS_WIDE inline constinit ::fixy::handle::ProcessLazy<HostFacts> host_facts_cell{};

// The profile of the host, which the load reads one time after the topology
// from the directory of the host profiles that the load takes, under the
// identity of the host (load_host_profile_in of fixy/os/HostProfile.h).  No
// directory, and a missing, stale, old or malformed file, give the defaults
// of the facts.  A profile changes only the placement of the threads and the
// timing of their waits, and never a bit of a result, so a wrong file can cost
// speed but no result.
// The cell is one object for the process, as the cell of the topology is.
// The load writes the measured futex wake of the kept profile as the wake
// cost of the process (fix_wake_cost_of below).
CRUCIBLE_PROCESS_WIDE inline constinit ::fixy::handle::ProcessLazy<::fixy::topology::HostProfile> host_profile_cell{};

// The SMT declaration of each host, which the trust of a profile with no
// measure of the SMT level takes (trust_of of fixy/os/HostProfile.h).  This
// constant is the one source of the declaration.  The hypervisor door of
// fixy/os gives the declaration of a guest: a guest with no hint of dedicated
// CPUs declares its pairs unconfirmed, and bare metal declares them trusted.
inline constexpr ::fixy::topology::SmtDeclaration host_smt_declaration = ::fixy::topology::SmtDeclaration::trusted;

// The facts of a topology, with the trust of its host.  Complexity: linear in
// the CPUs of the L3 groups, times the siblings of a CPU.
[[nodiscard]] inline HostFacts host_facts_of(::fixy::topology::Topology const& topo,
                                             ::fixy::topology::HostTrust const& trust) noexcept {
    return HostFacts{
        .l1d_bytes = topo.l1d_per_core_bytes(),
        .l2_bytes = topo.l2_per_core_bytes(),
        .l3_bytes = topo.l3_instance_bytes(),
        .process_cpus = topo.process_cpu_count(),
        .largest_l3_group_cores = ::fixy::topology::largest_l3_group_cores(topo, trust),
        .numa_nodes = topo.numa_nodes(),
        .thread_start_bytes = kThreadStartBytes,
    };
}

// Writes the measured futex wake of a kept profile as the wake cost of the
// process (fix_wake_cost_from_profile of fixy/os/SpinBudget.h).  A profile
// with no such measure writes nothing, so the probe or the default gives the
// wake cost.  A second write of a profile takes no effect.
inline void fix_wake_cost_of(::fixy::topology::HostProfile const& profile) noexcept {
    profile.futex_wake().match(
        [](::fixy::topology::Nanoseconds wake) noexcept {
            static_cast<void>(
                ::fixy::time::fix_wake_cost_from_profile(::foundation::os::WaitNanoseconds{std::uint64_t{wake.raw()}}));
        },
        []() noexcept {});
}

}  // namespace parallelism_rule_detail

// The load of the host facts reads sysfs, which can wait on the file system,
// and the gate of the load spins while a second load probes.  So the context
// owns Init, IO and Block for the probe, and Div for the spin.
template <typename Ctx>
concept CtxFitsHostFactsLoad = ::fixy::topology::CtxFitsTopologyLoad<Ctx>
                            && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Div>;

// The shape of a call of independent parts whose thread count the count door
// gives.
//   own_threads    the stages of a pipeline: one thread for each part, or each
//                  part on the calling thread when the working set stays in the
//                  private cache of one core
//   pool_loop      the parts of a loop on the workers of a pool: the factor of
//                  the rule with the cost of the join of a worker for each
//                  unit (apply_pool_join_cost), and never more than the parts
//   child_threads  the children of a spawn, whose count is fixed: one thread for
//                  each part when the work pays for the starts of all of them
//                  (the start cost), or each part on the calling thread
enum class PartShape : std::uint8_t {
    own_threads = 0,
    pool_loop = 1,
    child_threads = 2,
};

// The rule reads the facts of the host from the cell that load_host_facts
// fills, and it reads no file.  Before the load, it reads the fallback facts
// above.
//
// The facts differ from host to host, and a load on another thread can end
// between two reads.  So each public read of the facts, of a tier and of a
// decision takes the bare tag of Nondet: host_facts, classify,
// is_core_resident, recommend and are_host_facts_loaded.  The loops of the
// base read one count through the count door, count_threads, which takes no
// tag: it gives the count of the threads of a call of independent parts and
// never the facts.  A loop, a spawn and a pipeline of the base give the same
// bits for each count of threads, so the count changes the speed of a call
// and never its result.
//
// No object of the rule exists.  foundation/NoObject.h tells why no
// constructor and no byte route (std::bit_cast, std::start_lifetime_as)
// makes one.

class ParallelismRule final : ::foundation::NoObject<ParallelismRule> {
public:
    // Probes the topology of the host one time for the process, keeps it in
    // the cell, and gives its facts.  A second load probes nothing and gives
    // the facts of the first.  The probe reads sysfs with the tags of the
    // context, so only a context with IO reads the files of the host.
    template <typename Ctx>
        requires CtxFitsHostFactsLoad<Ctx>
    [[gnu::cold]] static HostFacts
    load_host_facts(Ctx const& ctx, ::foundation::core::Option<::fixy::topology::ProfileDirectory> const& profiles =
                                        ::foundation::core::none) noexcept {
        static_cast<void>(load_host_topology(ctx, profiles));
        return read_host_facts_();
    }

    // Probes the topology of the host one time for the process, as
    // load_host_facts does, and gives the kept topology as a Ref of the erased
    // brand.  The cell lives to the end of the process, so the Ref does too.
    // The first load also keeps the host profile of profiles, the directory
    // of the host profiles that the entry of the program gives, and writes
    // its measured futex wake as the wake cost of the process.  No directory
    // keeps the defaults of the facts, and a later load with a directory
    // reads no file.
    template <typename Ctx>
        requires CtxFitsHostFactsLoad<Ctx>
    [[nodiscard, gnu::cold]] static auto
    load_host_topology(Ctx const& ctx, ::foundation::core::Option<::fixy::topology::ProfileDirectory> const& profiles =
                                           ::foundation::core::none) noexcept {
        static_cast<void>(parallelism_rule_detail::host_topology.get_or_init(
            ctx, [&ctx]() noexcept { return ::fixy::topology::Topology::load(ctx); }));
        auto topology = ::foundation::core::erase_brand(
            std::as_const(parallelism_rule_detail::host_topology).get().expect("the load above ends the build"));
        // The read of the file comes before the gate of the cell, so a second
        // load that races the first spins only for the move of the profile
        // and not for a read of a file.  Two racing loads read the file two
        // times, and the cell keeps the profile of the first.  Each load
        // writes the wake cost from the kept profile, so the two write the
        // measure of one file.
        if (!parallelism_rule_detail::host_profile_cell.initialized()) {
            ::fixy::topology::HostProfile profile = ::fixy::topology::load_host_profile_in(
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx),
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx), *topology,
                profiles);
            parallelism_rule_detail::fix_wake_cost_of(*parallelism_rule_detail::host_profile_cell.get_or_init(
                ctx, [&profile]() noexcept { return std::move(profile); }));
        }
        // The facts come after the profile, because the count of the cores of a
        // group reads the trust that the profile measured.
        static_cast<void>(parallelism_rule_detail::host_facts_cell.get_or_init(
            ctx, [&topology]() noexcept { return parallelism_rule_detail::host_facts_of(*topology, host_trust()); }));
        return topology;
    }

    // Gives the value of visit on the host profile that a load keeps, or the
    // value of before_the_load before the end of the load, as
    // with_host_topology does.  The read probes nothing.  One acquire load.
    template <class Visit, class BeforeTheLoad>
        requires ::foundation::linear::HoldsNoLinearValue<Visit>
              && ::foundation::linear::HoldsNoLinearValue<BeforeTheLoad>
    [[nodiscard]] static auto with_host_profile(Visit&& visit, BeforeTheLoad&& before_the_load) noexcept {
        return std::as_const(parallelism_rule_detail::host_profile_cell)
            .get()
            .match([&visit](auto profile) noexcept { return ::foundation::linear::call_lent(visit, *profile); },
                   [&before_the_load]() noexcept { return ::foundation::linear::call_lent(before_the_load); });
    }

    // The trust of the host: the trust of the profile that a load keeps on
    // the CPUs that it covered, with the SMT declaration of the host for each
    // other CPU and each level that the profile did not measure, or the
    // declaration alone before the end of the load.  The trust changes the
    // placement of the threads and never a result, so the read takes no tag,
    // as count_threads does.  One acquire load.
    [[nodiscard]] static ::fixy::topology::HostTrust host_trust() noexcept {
        return with_host_profile(
            [](::fixy::topology::HostProfile const& profile) noexcept {
                return ::fixy::topology::trust_of(profile, parallelism_rule_detail::host_smt_declaration);
            },
            []() noexcept {
                return ::fixy::topology::HostTrust::of_declaration(parallelism_rule_detail::host_smt_declaration);
            });
    }

    // True after the end of a load of the host facts.  A load on another
    // thread can end at each instruction, so the read takes the bare tag of
    // Nondet.  One acquire load.
    [[nodiscard]] static bool are_host_facts_loaded(::foundation::effects::cap::Nondet /*nondet*/) noexcept {
        return parallelism_rule_detail::host_facts_cell.initialized();
    }

    // Gives the value of visit on the topology that a load keeps, or the value
    // of before_the_load before the end of the load.  The read probes nothing.
    // The door calls each body through the lent door of foundation/Linear.h,
    // so no body holds a linear value by value.  One acquire load.
    template <class Visit, class BeforeTheLoad>
        requires ::foundation::linear::HoldsNoLinearValue<Visit>
              && ::foundation::linear::HoldsNoLinearValue<BeforeTheLoad>
    [[nodiscard]] static auto with_host_topology(Visit&& visit, BeforeTheLoad&& before_the_load) noexcept {
        return parallelism_rule_detail::host_topology.get().match(
            [&visit](auto topology) noexcept { return ::foundation::linear::call_lent(visit, *topology); },
            [&before_the_load]() noexcept { return ::foundation::linear::call_lent(before_the_load); });
    }

    // The boundaries come from the host, so one byte count classifies
    // differently on two machines.
    [[nodiscard]] static constexpr Tier classify_for(HostFacts const& host, std::size_t ws_bytes) noexcept {
        if (ws_bytes <= host.l1d_bytes) return Tier::L1Resident;
        if (ws_bytes <= host.l2_bytes) return Tier::L2Resident;
        if (ws_bytes <= host.l3_bytes) return Tier::L3Resident;
        return Tier::DRAMBound;
    }

    // The facts of this host from the cell, or the fallback facts before the
    // load.  The read probes nothing.  The facts differ from host to host,
    // and a load can end between two calls, so the read takes the bare tag
    // of Nondet.
    [[nodiscard]] static HostFacts host_facts(::foundation::effects::cap::Nondet /*nondet*/) noexcept {
        return read_host_facts_();
    }

    [[nodiscard]] static Tier classify(::foundation::effects::cap::Nondet /*nondet*/, std::size_t ws_bytes) noexcept {
        return classify_for(read_host_facts_(), ws_bytes);
    }

    // The question a caller asks when it chooses between inline and
    // threaded work.  A set in one core's private cache is already hot
    // there, so a second worker buys invalidation traffic and nothing else.
    [[nodiscard]] static bool is_core_resident(::foundation::effects::cap::Nondet nondet,
                                               std::size_t ws_bytes) noexcept {
        return is_core_private_tier(classify(nondet, ws_bytes));
    }

    // The count of the threads that run the parts of a call of the shape,
    // with the budget, on a host: 1 runs each part on the calling thread.
    // own_threads gives 1 for a set in the private cache of one core, and
    // parts else.  child_threads gives 1 for such a set too, and for a set
    // whose work does not pay for the starts of parts threads, and parts else.
    // pool_loop gives the factor of the rule with the cost of a pool join, and
    // never more than parts.  Complexity: the decision of the rule.
    [[nodiscard]] static constexpr std::size_t count_threads_for(HostFacts const& host, PartShape shape,
                                                                 WorkBudget budget, std::size_t parts) noexcept {
        const std::size_t ws = budget.working_set_bytes();
        switch (shape) {
            case PartShape::own_threads:
                return is_core_private_tier(classify_for(host, ws)) ? 1 : parts;
            case PartShape::child_threads:
                return do_child_threads_pay_(host, ws, parts) ? parts : 1;
            case PartShape::pool_loop:
            default:
                return shape_loop_for(host, budget, parts).most_ranges.raw();
        }
    }

    // The shape of the call of a loop of parts independent parts, with the
    // budget, on a host: the factor of the rule with the cost of a pool join,
    // never more than parts, and the order of the members.  One range is the
    // calling thread.  Complexity: the decision of the rule.
    [[nodiscard]] static constexpr CallShape shape_loop_for(HostFacts const& host, WorkBudget budget,
                                                            std::size_t parts) noexcept {
        ParallelismDecision const decision = recommend_for(apply_pool_join_cost(host), budget);
        if (!decision.is_parallel()) return CallShape{};
        RangeCount const factor{
            ::foundation::core::narrow<std::uint32_t>(decision.factor).expect("a factor counts the cores of a host")};
        return CallShape{.most_ranges = factor, .order = decision.order}.with_at_most(parts);
    }

    // The count door: count_threads_for on the facts of this host.  It gives
    // a count and never the facts, so it takes no tag of Nondet: a loop, a
    // spawn and a pipeline of the base give the same bits for each count of
    // threads, so the count changes the speed of a call and never its result.
    //
    // The bodies of this door and of the two next ones are in
    // src/fixy/concurrent/ParallelismRule.cpp: a loop asks one time, so each unit
    // with a loop has one call and no copy of the decision.
    [[nodiscard]] static std::size_t count_threads(PartShape shape, WorkBudget budget, std::size_t parts) noexcept;

    // The shape of the call of a loop on this host: shape_loop_for on its facts.
    // It takes no tag of Nondet, as the count door does: the count and the order
    // change the speed of a loop and never its result.
    [[nodiscard]] static CallShape shape_loop(WorkBudget budget, std::size_t parts) noexcept;

    // The shape that a loop states, with at most one range for each part, or
    // shape_loop for a loop that states none.  Complexity: the decision of the
    // rule.
    [[nodiscard]] static CallShape shape_loop_or_stated(::foundation::core::Option<CallShape> stated, WorkBudget budget,
                                                        std::size_t parts) noexcept;

    // Where the threads begin that a loop or a spawn starts for a set of the budget on a
    // host: near the caller for a set that fits one L3 instance with some room, and spread
    // for a larger set, because each die reads the memory through a link of its own
    // (ThreadBegin of fixy/os/ThreadTasks.h).  The caller wrote most of the set, so threads
    // that share its L3 instance read it there.  A set of the whole instance leaves no room
    // for the stacks and the results (kNearStartEighths).  Complexity: O(1).
    [[nodiscard]] static constexpr MemberOrder order_starts_for(HostFacts const& host, WorkBudget budget) noexcept {
        std::size_t const eighth = host.l3_bytes / 8;
        return budget.working_set_bytes() <= eighth * parallelism_rule_detail::kNearStartEighths ? MemberOrder::near
                                                                                                 : MemberOrder::spread;
    }

    // order_starts_for on the facts of this host.  It takes no tag of Nondet, as the count
    // door does: the place of a start changes the speed of a call and never its result.
    [[nodiscard]] static MemberOrder order_starts(WorkBudget budget) noexcept;

    // Deterministic: the same host and the same budget always give the
    // same answer.  There is no randomness and no per-call-site state.
    [[nodiscard]] static constexpr ParallelismDecision recommend_for(HostFacts const& host,
                                                                     WorkBudget budget) noexcept {
        const std::size_t ws = budget.working_set_bytes();
        const std::size_t cores_avail = host.process_cpus == 0 ? 1 : host.process_cpus;
        const std::size_t group_cores = host.largest_l3_group_cores == 0 ? 1 : host.largest_l3_group_cores;

        ParallelismDecision dec;
        dec.tier = classify_for(host, ws);

        // The set is already hot in one core's private cache, so a
        // second worker buys invalidation traffic and nothing else.
        if (is_core_private_tier(dec.tier)) return dec;

        std::size_t ceiling = 1;
        MemberOrder order = MemberOrder::near;
        if (dec.tier == Tier::L3Resident) {
            // The set fits one L3 instance.  Each core of the group reads the
            // instance at its own rate, so the cap is the count of the cores of
            // the largest L3 group, and the members nearest to the caller take
            // the ranges.
            ceiling = cores_avail < group_cores ? cores_avail : group_cores;
        } else {
            // The memory feeds the set.  The factor follows how many L2-sized
            // pieces the set divides into.  Each die reads the memory through a
            // link of its own, so the members spread over the dies.
            order = MemberOrder::spread;
            const std::size_t l2 = host.l2_bytes == 0 ? 1 : host.l2_bytes;
            const std::size_t l2_pieces = ws / l2;
            const std::size_t pieces = l2_pieces == 0 ? 1 : l2_pieces;
            ceiling = parallelism_rule_detail::round_to_factor_ladder(pieces < cores_avail ? pieces : cores_avail);
        }

        // The factor with the least cost, of the powers of two below the cap of
        // the tier and the cap itself: ws / factor for the work of each thread
        // and factor times the start cost for the starts, and ws for the calling
        // thread alone.  Of two factors with one cost, the smaller one (the
        // start cost).
        std::size_t factor = 1;
        std::size_t least_cost = ws;
        const auto keep_cheaper = [&factor, &least_cost, &host, ws](std::size_t candidate) constexpr noexcept {
            const std::size_t cost = cost_of_threads_(host, ws, candidate, candidate);
            if (cost < least_cost) {
                factor = candidate;
                least_cost = cost;
            }
        };
        for (std::size_t candidate = 2; candidate < ceiling;
             candidate = ::foundation::core::saturating_mul(candidate, std::size_t{2})) {
            keep_cheaper(candidate);
        }
        if (ceiling >= 2) keep_cheaper(ceiling);
        // A factor of one is the calling thread alone, which is the
        // sequential decision.  A process of one CPU, a largest L3 group of
        // one core, and a set whose work does not pay for the starts of two
        // threads give that factor.
        if (factor < 2) return dec;
        dec.kind = ParallelismDecision::Kind::Parallel;
        dec.factor = factor;
        dec.order = order;
        return dec;
    }

    [[nodiscard]] static ParallelismDecision recommend(::foundation::effects::cap::Nondet /*nondet*/,
                                                       WorkBudget budget) noexcept {
        return recommend_for(read_host_facts_(), budget);
    }

    // A span read and written in place.  The byte count saturates, for
    // the reason working_set_bytes gives.
    template <typename T>
    [[nodiscard]] static constexpr WorkBudget budget_for_span(std::size_t count) noexcept {
        const std::size_t bytes = ::foundation::core::saturating_mul(count, sizeof(T));
        return WorkBudget{
            .read_bytes = bytes,
            .write_bytes = bytes,
            .item_count = count,
        };
    }

private:
    // The cost of ws bytes of work on cores cores with threads started threads, in
    // the bytes that one core walks in the same time (the start cost).  A loop
    // and a spawn ask this one function, so they price a thread the same way.
    [[nodiscard]] static constexpr std::size_t cost_of_threads_(HostFacts const& host, std::size_t ws,
                                                                std::size_t cores, std::size_t threads) noexcept {
        return ::foundation::core::saturating_add(ws / cores,
                                                  ::foundation::core::saturating_mul(threads, host.thread_start_bytes));
    }

    // True when a thread for each of the children costs less than all of them on the
    // calling thread.  One child never pays, because the caller only waits for it.
    [[nodiscard]] static constexpr bool do_child_threads_pay_(HostFacts const& host, std::size_t ws,
                                                              std::size_t children) noexcept {
        if (children < 2 || is_core_private_tier(classify_for(host, ws))) return false;
        const std::size_t cpus = host.process_cpus == 0 ? 1 : host.process_cpus;
        return cost_of_threads_(host, ws, children < cpus ? children : cpus, children) < ws;
    }

    // The facts of this host from the cell, or the fallback facts before the
    // load: the one read of the cell, behind the tagged reads and the count
    // door.
    [[nodiscard]] static HostFacts read_host_facts_() noexcept {
        return parallelism_rule_detail::host_facts_cell.get().match(
            [](auto facts) noexcept { return *facts; },
            []() noexcept { return parallelism_rule_detail::kFallbackHostFacts; });
    }
};

}  // namespace fixy::concurrent
