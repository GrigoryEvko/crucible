// Bench of the scaling of one call on a host of fixy/concurrent/PoolHost.h,
// for each count of members that the arguments name.
//
// Members
//   The members of a row are the caller, which is the main thread on slot 0 of
//   the spread of the run, and one seat on each later slot.  The seats take
//   the plan of the host (WorkerPlan::of_host), with the L3 groups and the
//   nodes in the steal order.  The plan gets a trust with no SMT level, so it
//   gives each slot a seat, also the second CPU of a core.
//
//   The slots take one CPU of each core first.  So the members of a growing
//   count fill one L3 group, then the groups of one socket, then the next
//   socket, and then the siblings.  Each row prints how many of its members are
//   the first CPU of their core and how many are siblings, and over how many L3
//   groups, dies and sockets they lie.  So a bend of the efficiency has a place.
//   Beside the groups and the dies stands the confidence of the machine model in
//   that level on the cores of the row (fixy/os/MachineModel.h), or mixed when
//   the cores have two answers.  A guest can name a level that its host does not
//   have, so a level that is only declared gives no cause of a bend.
//
// Work
//   One grain computes kBlocks blocks of Philox, about 20 us with no memory
//   access.  Each row has kGrainsEach grains for each member.  So the ideal
//   time of a row is the same for each count: the time of kGrainsEach grains
//   on one core.  The efficiency of a row is that time over its p50, and a loss
//   comes from the pool, from the clock of the cores and from the hypervisor,
//   and not from the memory.
//
// Rows
//   grain      one grain on the measuring core, the unit of the ideal time
//   grains     the grains of all members in one call of for_each_grain
//   joins      the same grains as the leaves of a tree of joins
//   joins idle the same tree after 50 us in which the caller spins, so the
//              seats sleep before it.  It is a text row, and the harness does
//              not judge it
//   empty      a call of kGrainsEach grains for each member with an empty body:
//              the cost of the posts, the takes and the end of a call
//   few        an empty call of 3 ranges beside sleeping seats
//   walk near  a read of 1.5 MiB for each member, in grains of 64 KiB.  The
//              part of 8 members on 8 cores fits an L3 group of 16 MiB, and each
//              call gives a part to the same member, so after the warmup the
//              part of a member lies in its own L3 group
//   walk far   a read of 16 MiB for each member, the same part in each call.  The
//              caller wrote the plane, so its pages lie on the node of the
//              caller, as the data of a caller of a parallel form does.  An L3
//              group of 16 MiB with one or two members holds a part of what they
//              read.  So the row shows the roof of that memory only with some
//              more members in each group.  The rows next of the orders read
//              other data in each call
//
//   The ideal time of a walk is the time of one member alone on its part.  Each
//   walk also prints the GB/s that its members read together, and the GB/s of
//   one member alone.  When the sum stays the same from one count to the next,
//   the memory bounds the row, and not the pool.
//
//   gap G us   the near walk in calls that follow each other after a gap of G us,
//              in which the caller spins.  A seat that parks in the gap starts
//              the next call late, and a seat that spins burns CPU time.  So the
//              row also prints the CPU time of a seat for each call
//
//   The rows of the grains and the joins run first for each count, then the near
//   walk for each count, then the far walk, and then the gaps.
//
// Commands
//       python3 utils/bin/loop bench --cores 9 bench_pool_scaling
//       python3 utils/bin/loop bench --scale 104 bench_pool_scaling -- 8 9 16 24 32 56 64 104
//       python3 utils/bin/loop bench --scale 104 --rows compute,gaps bench_pool_scaling -- 8 16 56 104
//   The words compute, walks and gaps select the rows of that part, and with no
//   such word each part runs.  With no count, the counts are 2, 4 and 8.  A count
//   above the slots of the run ends the bench.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Reductions.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/Args.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Topology.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Philox.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
using ::foundation::core::GrainId;
using ::foundation::core::GrainPlan;

// A context that runs a host.
using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

constexpr std::size_t kMostSeats = 223;
using Host = cc::PoolHost<kMostSeats, 1>;
using Worker = cc::PoolWorker<kMostSeats, 1>;

// The blocks of one grain, and the grains of each member in one row.
constexpr std::uint64_t kBlocks = 3500;
constexpr std::size_t kGrainsEach = 16;
constexpr cc::CallShape kFewRanges{.most_ranges = cc::RangeCount{3}};
constexpr std::size_t kWarmup = 10;
constexpr std::size_t kSamples = 200;
constexpr std::size_t kEmptySamples = 2000;
// The spin of the caller before each sample of the row joins idle.
constexpr std::uint64_t kIdleNanos = 50000;
// The gaps between two calls in microseconds, and the calls of one row of gaps.
constexpr ::fixy::FixedArray<std::uint64_t, 5> kGapMicros{0, 5, 10, 20, 100};
constexpr std::size_t kGapSamples = 1000;
// The most counts of one run, and the reports: the three units, and grains,
// joins, empty, few, the two walks and the gaps of each count.
constexpr std::size_t kMostCounts = 12;
constexpr std::size_t kReports = 3 + (6 + kGapMicros.size()) * kMostCounts;
// The floats of a grain of a walk, 64 KiB.
constexpr std::size_t kWalkGrain = 16384;

// One kind of walk: the grains of each member and the samples of its row.
struct WalkKind {
    ::fixy::TextView name;
    std::size_t grains_each = 0;
    std::size_t samples = 0;
};
constexpr WalkKind kNearWalk{.name = "walk near", .grains_each = 24, .samples = 500};
constexpr WalkKind kFarWalk{.name = "walk far", .grains_each = 256, .samples = 40};

struct MemberCountTag final {};
// A count of the members of a row: the caller and its seats.
using MemberCount = ::fixy::Id<MemberCountTag, std::uint32_t>;
using MemberCounts = ::fixy::FixedList<MemberCount, kMostCounts>;
using RowName = ::fixy::FixedText<64>;
using IdleSamples = ::fixy::FixedList<std::uint64_t, kSamples>;

// One grain: kBlocks blocks of the stream of the grain.  It is out of line and
// has no clone, so each row runs one machine code.
[[nodiscard, gnu::noipa]] std::uint32_t compute_grain(std::uint64_t grain) noexcept {
    std::uint32_t mixed = 0;
    for (std::uint64_t block = 0; block < kBlocks; ++block) {
        ::fixy::Philox4x32::Counter const words = ::fixy::Philox4x32::generate(block, grain);
        mixed ^= words.at(::foundation::core::index<0>());
    }
    return mixed;
}

// The tree sum of the grains [first, end) of the plane, the kernel of the
// parallel sums (foundation/core/Reduce.h).  It is out of line and has no clone,
// as compute_grain.
[[nodiscard, gnu::noipa]] float sum_grains(::fixy::View<float const> plane, std::size_t first,
                                           std::size_t end) noexcept {
    return ::fixy::sum_by_tree(
        plane.window(first * kWalkGrain, (end - first) * kWalkGrain).expect("the grains lie in the plane"));
}

[[nodiscard]] RowName row_name(MemberCount members, ::fixy::TextView kind) noexcept {
    RowName name{};
    static_cast<void>(::fixy::format(name, "host {} members {}", members.raw(), kind)
                          .expect("the name of a row fits in 64 characters"));
    return name;
}

// The report of one row on the CPU of slot 0.
template <class Body>
[[nodiscard]] bench::Report measure_row(RowName const& name, bench::Spread const& spread, std::size_t samples,
                                        Body&& body) {
    bench::Run run{name};
    static_cast<void>(run.batch(1).warmup(kWarmup).samples(samples));
    static_cast<void>(run.core(spread.of_slot(bench::ThreadSlot{0}).expect("a spread has slot 0")));
    return run.measure(static_cast<Body&&>(body));
}

// The CPUs of the slots [1, members), one for each seat.
[[nodiscard]] ::fixy::AffinityMask cpus_of_seats(bench::Spread const& spread, MemberCount members) noexcept {
    ::fixy::AffinityMask mask{};
    for (std::uint32_t slot = 1; slot < members.raw(); ++slot) {
        ::fixy::CpuIndex const cpu = spread.of_slot(bench::ThreadSlot{slot}).expect("a slot of the spread");
        mask = ::fixy::AffinityLattice::join(
            mask, ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a spread has a mask"));
    }
    return mask;
}

// The parts of the rows and the counts of members of a run.
struct Selection {
    bool has_compute = false;
    bool has_walks = false;
    bool has_gaps = false;
    MemberCounts counts{};
};

// The selection of the arguments.  With no word of a part, each part runs, and
// with no count, the counts are 2, 4 and 8 as far as the slots allow.
[[nodiscard]] Selection selection_of(::fixy::os::Args const& arguments, bench::Spread const& spread) noexcept {
    Selection selected{};
    bool is_program = true;
    for (::fixy::CText const argument : arguments) {
        ::fixy::TextView const word = argument.view();
        if (is_program) {
            is_program = false;
        } else if (word == ::fixy::TextView{"compute"}) {
            selected.has_compute = true;
        } else if (word == ::fixy::TextView{"walks"}) {
            selected.has_walks = true;
        } else if (word == ::fixy::TextView{"gaps"}) {
            selected.has_gaps = true;
        } else {
            std::uint32_t const members = ::fixy::parse<std::uint32_t>(word).match(
                [](std::uint32_t parsed) noexcept { return parsed; },
                [word](::fixy::ParseError) noexcept -> std::uint32_t {
                    ::fixy::fatal("the argument '{}' is no count of members and no part of the rows", word);
                });
            if (members < 2 || members > spread.count() || members > kMostSeats + 1) {
                ::fixy::fatal("a row of {} members needs 2 members or more, and at most the {} slots of the run and {}",
                              members, spread.count(), kMostSeats + 1);
            }
            static_cast<void>(
                selected.counts.append(MemberCount{members}).expect("a run takes at most kMostCounts counts"));
        }
    }
    if (!selected.has_compute && !selected.has_walks && !selected.has_gaps) {
        selected.has_compute = true;
        selected.has_walks = true;
        selected.has_gaps = true;
    }
    if (selected.counts.size() != 0) return selected;
    for (std::uint32_t members = 2; members <= 8 && members <= spread.count(); members *= 2) {
        static_cast<void>(selected.counts.append(MemberCount{members}).expect("three counts fit"));
    }
    return selected;
}

// The tree of joins over the grains [first, first + count).
void join_grains(Worker& worker, std::size_t first, std::size_t count) noexcept {
    if (count == 1) {
        bench::do_not_optimize(compute_grain(first));
        return;
    }
    std::size_t const half = count / 2;
    worker.join([first, half](Worker& near) noexcept { join_grains(near, first, half); },
                [first, half, count](Worker& far) noexcept { join_grains(far, first + half, count - half); });
}

// The value of a rank of the samples.  Complexity: O(n^2) for the n samples.
[[nodiscard]] std::uint64_t value_of_rank(::fixy::View<std::uint64_t const> samples, std::size_t rank) noexcept {
    for (std::uint64_t const value : samples) {
        std::size_t below = 0;
        std::size_t at_or_below = 0;
        for (std::uint64_t const other : samples) {
            below += other < value ? 1 : 0;
            at_or_below += other <= value ? 1 : 0;
        }
        if (below <= rank && at_or_below > rank) return value;
    }
    return 0;
}

// Where the members of a row lie (the members).
struct MemberPlaces {
    // The members on the first CPU of their core, and the members on a CPU
    // whose core has a member with a lower number.
    std::uint32_t cores = 0;
    std::uint32_t siblings = 0;
    std::uint32_t l3_groups = 0;
    std::uint32_t dies = 0;
    std::uint32_t sockets = 0;
    // The confidence of the machine model in the two levels on these cores.
    ::fixy::TextView l3_confidence{};
    ::fixy::TextView die_confidence{};
};

// The name of the confidence of the machine model in a level on the cores of the
// CPUs, or mixed when two cores have two answers.  Complexity: linear in the
// CPUs, times the siblings of a core.
[[nodiscard]] ::fixy::TextView confidence_on(::fixy::AffinityMask const& cpus,
                                             ::fixy::topology::TopologyLevel level) noexcept {
    ::fixy::topology::Topology const& topology = *bench::detail::harness_topology();
    ::fixy::topology::HostTrust const trust = cc::ParallelismRule::host_trust();
    ::fixy::topology::LevelConfidence shared = ::fixy::topology::LevelConfidence::unconfirmed;
    bool is_first = true;
    for (::fixy::CpuIndex const cpu : cpus) {
        ::fixy::topology::LevelConfidence const own = trust.trust_of_core(topology, cpu).confidence(level);
        if (!is_first && own != shared) return "mixed";
        shared = own;
        is_first = false;
    }
    return ::fixy::topology::confidence_name(shared);
}

// The places of the CPUs of a row on the host.  Complexity: linear in the CPUs,
// times the siblings of a core, the L3 groups, the dies and the sockets.
[[nodiscard]] MemberPlaces places_of(::fixy::AffinityMask const& cpus) noexcept {
    ::fixy::topology::Topology const& topology = *bench::detail::harness_topology();
    MemberPlaces places{};
    ::fixy::BitSet<::fixy::topology::Topology::package_capacity> sockets{};
    for (::fixy::CpuIndex const cpu : cpus) {
        bool is_sibling = false;
        for (::fixy::CpuIndex const other : topology.siblings_of(cpu))
            is_sibling = is_sibling || (other.raw() < cpu.raw() && cpus.holds(other));
        places.cores += is_sibling ? 0 : 1;
        places.siblings += is_sibling ? 1 : 0;
        for (::fixy::topology::CpuFacts const facts : topology.facts_of(cpu)) {
            for (::fixy::topology::PackageSlot const socket : facts.package()) {
                sockets.set(::fixy::Index<::fixy::topology::Topology::package_capacity>::check(socket.raw())
                                .expect("a socket is below the capacity of the probe"));
            }
        }
    }
    for (::fixy::AffinityMask const& group : topology.l3_groups())
        places.l3_groups += ::fixy::AffinityLattice::meet(group, cpus).is_empty() ? 0U : 1U;
    for (::fixy::AffinityMask const& die : topology.dies())
        places.dies += ::fixy::AffinityLattice::meet(die, cpus).is_empty() ? 0U : 1U;
    places.sockets = ::fixy::narrow<std::uint32_t>(sockets.size()).expect("a host has at most 64 sockets");
    places.l3_confidence = confidence_on(cpus, ::fixy::topology::TopologyLevel::l3_group);
    places.die_confidence = confidence_on(cpus, ::fixy::topology::TopologyLevel::die);
    return places;
}

// Prints the ideal time over the p50 of a row, and the places of its members.
void print_efficiency(MemberCount members, ::fixy::TextView kind, double ideal_ns, double p50_ns,
                      MemberPlaces const& places) noexcept {
    bench::print(
        "host {} members {}: efficiency {} of the ideal {} us  ({} cores, {} siblings, {} L3 groups {}, {} dies {}, {} "
        "sockets)\n",
        members.raw(), kind, ::fixy::Fixed<3>{p50_ns > 0 ? ideal_ns / p50_ns : 0.0},
        ::fixy::Fixed<1>{ideal_ns / 1000.0}, places.cores, places.siblings, places.l3_groups, places.l3_confidence,
        places.dies, places.die_confidence, places.sockets);
}

// The GB/s of a read of the grains of a walk in a time.
[[nodiscard]] double gigabytes_per_second(std::size_t grains, double time_ns) noexcept {
    return time_ns > 0 ? static_cast<double>(grains * kWalkGrain * sizeof(float)) / time_ns : 0.0;
}

// The places of the caller and of the seats of a count of members.
[[nodiscard]] MemberPlaces places_of_members(bench::Spread const& spread, MemberCount members) noexcept {
    ::fixy::CpuIndex const caller = spread.of_slot(bench::ThreadSlot{0}).expect("a spread has slot 0");
    return places_of(::fixy::AffinityLattice::join(
        cpus_of_seats(spread, members),
        ::foundation::algebra::lattices::mask_of_cpu(caller).expect("a CPU of a spread has a mask")));
}

// The host of a count of members, with one seat on each slot after slot 0.
[[nodiscard]] ::fixy::Box<Host> start_host(PoolCtx const& ctx, bench::Spread const& spread,
                                           MemberCount members) noexcept {
    ::fixy::AffinityMask const seats = cpus_of_seats(spread, members);
    cc::WorkerPlan<kMostSeats> const plan =
        cc::WorkerPlan<kMostSeats>::of_host(
            eff::testing::test().alloc, *bench::detail::harness_topology(),
            ::fixy::topology::HostTrust::of_declaration(::fixy::topology::SmtDeclaration::unconfirmed), seats,
            cc::WorkerCount{members.raw() - 1}, cc::CallerPlace::none)
            .expect("the slots of the run give a plan");
    CRUCIBLE_FATAL_INVARIANT(plan.count() + 1 == members.raw());
    return cc::mint_pool_host<kMostSeats, 1>(ctx, ::fixy::thread::ThreadOptions{}, plan)
        .expect("the bench starts each seat of the host");
}

// The rows of one count of members that read no memory.
void add_compute_rows(MemberCount members, bench::Spread const& spread, double ideal_ns,
                      ::fixy::FixedList<bench::Report, kReports>& reports) noexcept {
    PoolCtx const ctx{eff::testing::bg()};
    MemberPlaces const places = places_of_members(spread, members);
    ::fixy::Box<Host> const host = start_host(ctx, spread, members);
    std::size_t const grains = kGrainsEach * members.raw();
    auto const run_grains = [&host, &ctx, grains](cc::CallShape shape, auto const& body) noexcept {
        bool const has_ended = host->run(ctx, [&body, shape, grains](Worker& caller) noexcept {
            cc::TaskScope scope{};
            return caller.for_each_span(scope, GrainPlan<1>{::fixy::ElementCount{grains}}, shape, body).is_ok();
        });
        bench::do_not_optimize(has_ended);
    };
    auto const compute = [](Worker& /*worker*/, cc::GrainSpan span) noexcept {
        for (std::size_t grain = span.first().raw(); grain < span.end().raw(); ++grain)
            bench::do_not_optimize(compute_grain(grain));
    };
    auto const nothing = [](Worker& /*worker*/, cc::GrainSpan /*span*/) noexcept {};
    cc::CallShape const each{.most_ranges = cc::RangeCount{members.raw()}};
    auto const run_joins = [&host, &ctx, grains]() noexcept {
        bool const has_ended = host->run(ctx, [grains](Worker& caller) noexcept {
            join_grains(caller, 0, grains);
            return true;
        });
        bench::do_not_optimize(has_ended);
    };

    bench::Report of_grains = measure_row(row_name(members, "grains"), spread, kSamples,
                                          [&run_grains, &compute, each]() noexcept { run_grains(each, compute); });
    print_efficiency(members, "grains", ideal_ns, of_grains.pct.p50, places);
    bench::add_report(reports, std::move(of_grains));
    bench::Report of_joins = measure_row(row_name(members, "joins"), spread, kSamples, run_joins);
    print_efficiency(members, "joins", ideal_ns, of_joins.pct.p50, places);
    bench::add_report(reports, std::move(of_joins));

    IdleSamples idle{};
    for (std::size_t sample = 0; sample < kSamples; ++sample) {
        std::uint64_t const idle_end = bench::detail::read_monotonic_ns() + kIdleNanos;
        while (bench::detail::read_monotonic_ns() < idle_end)
            CRUCIBLE_SPIN_PAUSE;
        std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
        run_joins();
        static_cast<void>(idle.append(bench::detail::read_monotonic_ns() - started_ns).expect("a row of samples"));
    }
    std::uint64_t const idle_p50 = value_of_rank(idle.view(), kSamples / 2);
    bench::print(
        "host {} members joins idle  p50={} ns  p99={} ns  max={} ns  (a text row: the harness does not judge it)\n",
        members.raw(), idle_p50, value_of_rank(idle.view(), kSamples * 99 / 100),
        value_of_rank(idle.view(), kSamples - 1));
    print_efficiency(members, "joins idle", ideal_ns, static_cast<double>(idle_p50), places);

    bench::add_report(reports, measure_row(row_name(members, "empty"), spread, kEmptySamples,
                                           [&run_grains, &nothing, each]() noexcept { run_grains(each, nothing); }));
    bench::add_report(reports, measure_row(row_name(members, "few"), spread, kEmptySamples,
                                           [&run_grains, &nothing]() noexcept { run_grains(kFewRanges, nothing); }));
}

// The row of one walk for one count of members.  ALONE_NS is the time of one
// member alone on its part.
void add_walk_row(MemberCount members, bench::Spread const& spread, WalkKind const& kind, double alone_ns,
                  ::fixy::View<float const> plane, ::fixy::FixedList<bench::Report, kReports>& reports) noexcept {
    PoolCtx const ctx{eff::testing::bg()};
    ::fixy::Box<Host> const host = start_host(ctx, spread, members);
    std::size_t const grains = kind.grains_each * members.raw();
    cc::CallShape const each{.most_ranges = cc::RangeCount{members.raw()}};
    auto const walk = [plane](Worker& /*worker*/, cc::GrainSpan span) noexcept {
        bench::do_not_optimize(sum_grains(plane, span.first().raw(), span.end().raw()));
    };
    bench::Report of_walk =
        measure_row(row_name(members, kind.name), spread, kind.samples, [&host, &ctx, &walk, each, grains]() noexcept {
            bool const has_ended = host->run(ctx, [&walk, each, grains](Worker& caller) noexcept {
                cc::TaskScope scope{};
                return caller.for_each_span(scope, GrainPlan<1>{::fixy::ElementCount{grains}}, each, walk).is_ok();
            });
            bench::do_not_optimize(has_ended);
        });
    print_efficiency(members, kind.name, alone_ns, of_walk.pct.p50, places_of_members(spread, members));
    bench::print("host {} members {}: {} GB/s together, {} GB/s for one member alone\n", members.raw(), kind.name,
                 ::fixy::Fixed<1>{gigabytes_per_second(grains, of_walk.pct.p50)},
                 ::fixy::Fixed<1>{gigabytes_per_second(kind.grains_each, alone_ns)});
    bench::add_report(reports, std::move(of_walk));
}

// The CPU time of the seats at one reading, and the count of the seats that the
// reading holds.
struct SeatTime {
    std::uint64_t cpu_ns = 0;
    std::uint32_t seats = 0;
};

// Reads the CPU clock of each thread of the process but the caller, at most
// kPauseThreads threads.  The clock also counts a thread that runs now.
// Complexity: some reads of procfs for each thread.
[[nodiscard]] SeatTime read_seat_time(::fixy::process::ThreadId caller) noexcept {
    ::fixy::FixedList<bench::ThreadDelay, bench::kPauseThreads> threads{};
    bench::detail::read_thread_delays(threads);
    SeatTime time{};
    for (bench::ThreadDelay const& thread : threads) {
        if (thread.tid == caller) continue;
        time.cpu_ns += thread.cpu_ns;
        time.seats += 1;
    }
    return time;
}

// The rows of the gaps for one count of members: the near walk in calls with a
// gap between two of them.  ALONE_NS is the time of one member alone on its part.
void add_gap_rows(MemberCount members, bench::Spread const& spread, double alone_ns, ::fixy::View<float const> plane,
                  ::fixy::FixedList<bench::Report, kReports>& reports) noexcept {
    PoolCtx const ctx{eff::testing::bg()};
    MemberPlaces const places = places_of_members(spread, members);
    ::fixy::process::ThreadId const caller_thread = ::fixy::process::current_thread(ctx);
    ::fixy::Box<Host> const host = start_host(ctx, spread, members);
    std::size_t const grains = kNearWalk.grains_each * members.raw();
    cc::CallShape const each{.most_ranges = cc::RangeCount{members.raw()}};
    auto const walk = [plane](Worker& /*worker*/, cc::GrainSpan span) noexcept {
        bench::do_not_optimize(sum_grains(plane, span.first().raw(), span.end().raw()));
    };
    for (std::uint64_t const gap_us : kGapMicros) {
        SeatTime before{};
        ::fixy::HeapArray<double> times = ::fixy::mint_heap_array(
            eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<kGapSamples>(), 0.0);
        for (std::size_t call = 0; call < kWarmup + kGapSamples; ++call) {
            if (call == kWarmup) before = read_seat_time(caller_thread);
            std::uint64_t const gap_end = bench::detail::read_monotonic_ns() + gap_us * 1000;
            while (bench::detail::read_monotonic_ns() < gap_end)
                CRUCIBLE_SPIN_PAUSE;
            std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
            bool const has_ended = host->run(ctx, [&walk, each, grains](Worker& caller) noexcept {
                cc::TaskScope scope{};
                return caller.for_each_span(scope, GrainPlan<1>{::fixy::ElementCount{grains}}, each, walk).is_ok();
            });
            std::uint64_t const ended_ns = bench::detail::read_monotonic_ns();
            bench::do_not_optimize(has_ended);
            if (call >= kWarmup) times.set(call - kWarmup, static_cast<double>(ended_ns - started_ns));
        }
        SeatTime const after = read_seat_time(caller_thread);
        ::fixy::FixedText<16> kind{};
        static_cast<void>(::fixy::format(kind, "gap {} us", gap_us).expect("the name of a gap fits in 16 characters"));
        bench::Report of_gap = bench::report_of_samples(
            bench::format_name("host {} members gap {} us", members.raw(), gap_us), ::fixy::ElementCount{1}, times);
        print_efficiency(members, kind.view(), alone_ns, of_gap.pct.p50, places);
        double const seat_calls = static_cast<double>(after.seats) * static_cast<double>(kGapSamples);
        bench::print("host {} members gap {} us: a seat runs {} us of CPU time for each call, over {} seats\n",
                     members.raw(), gap_us,
                     ::fixy::Fixed<1>{seat_calls > 0
                                          ? static_cast<double>(after.cpu_ns - before.cpu_ns) / seat_calls / 1000.0
                                          : 0.0},
                     after.seats);
        bench::add_report(reports, std::move(of_gap));
    }
}

// The time of one member alone on its part of a walk, whose report goes into
// the reports.
[[nodiscard]] double measure_alone(bench::Spread const& spread, WalkKind const& kind, ::fixy::View<float const> plane,
                                   ::fixy::FixedList<bench::Report, kReports>& reports) noexcept {
    float sum = 0.0F;
    bench::Report alone =
        measure_row(row_name(MemberCount{1}, kind.name), spread, kind.samples,
                    [plane, &sum, &kind]() noexcept { sum = sum_grains(plane, 0, kind.grains_each); });
    bench::do_not_optimize(sum);
    double const alone_ns = alone.pct.p50;
    bench::add_report(reports, std::move(alone));
    return alone_ns;
}

int run_bench(::fixy::os::Args const& arguments) {
    bench::JsonTail const json = bench::env_json();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    Selection const selected = selection_of(arguments, spread);
    MemberCounts const& counts = selected.counts;
    bench::print("  {} slots from cpu{}, {}\n", spread.count(),
                 bench::printed_cpu(spread.of_slot(bench::kMeasuringSlot)),
                 spread.source() == bench::SpreadSource::Claim
                     ? ::fixy::TextView{"the claimed cores"}
                     : ::fixy::TextView{"the CPUs of the affinity, one for each core first"});
    if (spread.count() != 0) {
        bench::pin_calling_thread_to(spread.of_slot(bench::ThreadSlot{0}).expect("a spread has slot 0"))
            .expect("the pin of the main thread to slot 0");
    }
    ::fixy::FixedList<bench::Report, kReports> reports{};
    if (selected.has_compute) {
        std::uint32_t mixed = 0;
        bench::Report grain = measure_row(row_name(MemberCount{1}, "grain"), spread, kSamples,
                                          [&mixed]() noexcept { mixed ^= compute_grain(1); });
        bench::do_not_optimize(mixed);
        double const compute_ns = grain.pct.p50 * static_cast<double>(kGrainsEach);
        bench::add_report(reports, std::move(grain));
        for (MemberCount const members : counts)
            add_compute_rows(members, spread, compute_ns, reports);
    }
    if (selected.has_walks || selected.has_gaps) {
        std::uint32_t most = 1;
        for (MemberCount const members : counts)
            most = ::fixy::max(most, members.raw());
        std::size_t const grains_each = selected.has_walks ? kFarWalk.grains_each : kNearWalk.grains_each;
        ::fixy::HeapArray<float> const plane = ::fixy::mint_heap_array(
            eff::testing::test().alloc,
            ::fixy::HeapCount<float>::expect_fits(grains_each * kWalkGrain * most, "the plane fits a layout"),
            0x1p-20F);
        double const near_ns = measure_alone(spread, kNearWalk, plane.view(), reports);
        if (selected.has_walks) {
            for (MemberCount const members : counts)
                add_walk_row(members, spread, kNearWalk, near_ns, plane.view(), reports);
            double const far_ns = measure_alone(spread, kFarWalk, plane.view(), reports);
            for (MemberCount const members : counts)
                add_walk_row(members, spread, kFarWalk, far_ns, plane.view(), reports);
        }
        if (selected.has_gaps) {
            for (MemberCount const members : counts)
                add_gap_rows(members, spread, near_ns, plane.view(), reports);
        }
    }
    bench::emit_reports(reports.view(), json);
    return 0;
}

}  // namespace

int main() { return run_bench(::fixy::os::args()); }
