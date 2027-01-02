// The count of the system calls of one load of the topology of this host
// (fixy/os/Topology.h).
//
// The first session of a program loads the topology before its first region, so
// the load must read one file for each group of the host and not each file of
// each CPU.  A traced child loads the topology between two calls of getpid, and
// the parent counts the system calls between them.  The bound follows from the
// facts of the host, which the parent loaded before: its cores, its caches, its
// dies, its packages, its nodes and its offline CPUs.  A host whose cores are not
// alike gives the bound of a probe that reads the caches of each CPU.  The test
// reads no clock.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/Topology.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Cpuid.h>
#include <foundation/os/Errno.h>

#include "child_probe.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace fp = ::fixy::process;
using namespace ::fixy::topology;
using child_probe::kGetpidNumber;
using ::foundation::algebra::lattices::AffinityLattice;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The child loads some hundred files, so the limit only ends a child that stands.
constexpr fp::WaitLimit kLimit{60000};

// The calls of one small file: its open, its read, the read of its end and its
// close.
constexpr std::size_t kCallsOfAFile = 4;

// The files that each host has one time, such as the list of the present CPUs, the
// cluster id of the first CPU and the mode of the huge pages.
constexpr std::size_t kSingleFiles = 12;

// The calls that read no file: the listings of four directories, the longer read of
// /proc/cpuinfo, and the memory of the tables.
constexpr std::size_t kOtherCalls = 96;

// True when the caches of level 1 and 2 of this host are those of one core each, and
// the processor tells it, so the load reads the files of the first core alone.
[[nodiscard]] bool has_alike_cores(Topology const& host) {
#if defined(__x86_64__)
    if (!::foundation::os::has_caches_of_one_core()) return false;
    for (CacheGroup const& cache : host.cache_groups()) {
        if (cache.level.raw() > 2) continue;
        CpuIndex const first = cache.cpus.first().value_or(CpuIndex{0});
        AffinityMask const own = ::foundation::algebra::lattices::mask_of_cpu(first).value_or(AffinityMask{});
        if (cache.cpus != AffinityLattice::join(own, host.siblings_of(first))) return false;
    }
    return host.cache_groups().size() != 0;
#else
    static_cast<void>(host);
    return false;
#endif
}

// The most files that one load reads on this host.  Complexity: linear in the caches.
[[nodiscard]] std::size_t most_files_of(Topology const& host) {
    std::size_t const online = host.online_cpus().popcount();
    std::size_t const offline = AffinityLattice::difference(host.present_cpus(), host.online_cpus()).popcount();
    CpuIndex const first = host.online_cpus().first().value_or(CpuIndex{0});
    std::size_t caches_of_first = 0;
    std::size_t far_caches = 0;
    for (CacheGroup const& cache : host.cache_groups()) {
        if (cache.cpus.holds(first)) ++caches_of_first;
        if (cache.level.raw() > 2) ++far_caches;
    }
    std::size_t const die_files = host.die_source() == DieSource::Sysfs ? host.dies().size() : online;
    std::size_t const of_groups = kSingleFiles + host.num_cores() + die_files + 2 * host.clusters().size()
                                + 2 * host.packages().size() + 2 * host.numa_nodes() + offline;
    constexpr std::size_t kFilesOfACache = 5;
    if (has_alike_cores(host)) return of_groups + kFilesOfACache * caches_of_first + 2 * far_caches;
    constexpr std::size_t kIdsOfACpu = 4;
    return of_groups + online * (kIdsOfACpu + kFilesOfACache * caches_of_first);
}

// The system calls of a load in a traced child, or none on a host that refuses the
// trace, such as the emulator of a cross build.
[[nodiscard]] ::fixy::Option<std::size_t> count_calls_of_load() {
    ::fixy::Result<fp::TracedChild, ::foundation::os::Errno> started =
        fp::spawn_traced_child(kTest, fp::TracedMemory::sealed, [] noexcept {
            static_cast<void>(fp::current_process(kTest));
            Topology const loaded = Topology::load(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
            static_cast<void>(fp::current_process(kTest));
            fp::exit_now(kTest, loaded.source() == Topology::Source::Sysfs ? 0 : 1);
        });
    if (started.is_err() && started.err().value_or(::foundation::os::Errno::eio) == ::foundation::os::Errno::eperm) {
        return ::fixy::none;
    }
    fp::TracedChild child = std::move(started).expect("the test starts a traced child");
    std::size_t marks = 0;
    std::size_t calls = 0;
    auto const count_entry = [&marks, &calls](fp::SyscallEntry const& entry) noexcept {
        if (entry.number() == kGetpidNumber) {
            ++marks;
        } else if (marks == 1) {
            ++calls;
        }
    };
    auto const visit = [&count_entry](fp::SyscallStop const& stop) noexcept {
        stop.match(count_entry, [](fp::SyscallExit const&) noexcept {});
    };
    fp::ChildReport const report =
        fp::trace_within(std::move(child), kLimit, visit).expect("the test traces its child");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(kTest, marks == 2);
    return ::fixy::Option<std::size_t>::some(calls);
}

void test_a_load_reads_one_file_for_each_group() {
    Topology const host = Topology::load(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    if (host.source() != Topology::Source::Sysfs) {
        ::fixy::check::pass(kTest, "  [skipped] the host names no CPU in sysfs\n");
        return;
    }
    std::size_t const most = kOtherCalls + kCallsOfAFile * most_files_of(host);
    count_calls_of_load().match(
        [&host, most](std::size_t calls) {
            ::fixy::report(::fixy::Sink::Err, "  one load: {} system calls, at most {}, for {} CPUs in {} cores\n",
                           calls, most, host.num_smt_threads(), host.num_cores());
            // A count of zero is a trace that saw nothing, and it proves nothing.
            CRUCIBLE_TEST_ASSERT(kTest, calls != 0 && calls <= most);
        },
        [] { ::fixy::check::pass(kTest, "  [skipped] the host refuses the trace of a child\n"); });
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_topology_load_calls:\n");
    test_a_load_reads_one_file_for_each_group();
    ::fixy::check::pass(kTest, "test_topology_load_calls: ALL PASSED\n");
    return 0;
}
