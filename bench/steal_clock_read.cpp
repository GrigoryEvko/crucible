// The steal clock of the host for the cores of CRUCIBLE_BENCH_CORE_ORDER, for
// loop bench (utils/assay/loop/bench.py).  loop bench runs this tool before
// and after each run, outside the claim, with the cores of the claim in that
// variable, and through the launcher of the capabilities.  Each core gives one
// line on standard output:
//   cpuN NS        the steal of the core in ns, from a read that is whole
//   cpuN torn      the host wrote the record of the core in each try
//   cpuN no_cpu    the kernel has no such CPU
// The exit is 0 when the clock read, 3 when the clock did not load (bare
// metal, another hypervisor, aarch64, or no capability), and 4 when the read
// failed as a whole.  A variable with no core gives no line and the exit 0.
// The tool is no bench, so `loop bench` lists it as no bench target.

#include "bench_harness.h"

#include <crucible/perf/StealClock.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

namespace {

// The exits of the tool.
constexpr int kExitRead = 0;
constexpr int kExitNotLoaded = 3;
constexpr int kExitReadFailed = 4;

// One line of a core of a reading.
void print_core(crucible::perf::CoreSteal const& core) noexcept {
    core.steal().match(
        [&core](std::uint64_t steal_ns) noexcept {
            ::fixy::report(::fixy::Sink::Out, "cpu{} {}\n", core.cpu.raw(), steal_ns);
        },
        [&core](crucible::perf::StealCoreError error) noexcept {
            ::fixy::report(::fixy::Sink::Out, "cpu{} {}\n", core.cpu.raw(),
                           error == crucible::perf::StealCoreError::torn ? ::fixy::TextView{"torn"}
                                                                         : ::fixy::TextView{"no_cpu"});
        });
}

}  // namespace

int main() {
    bench::CoreOrder const cores = bench::read_core_order();
    if (cores.size() == 0) return kExitRead;
    ::fixy::Option<crucible::perf::StealClock> loaded = crucible::perf::load_steal_clock(
        ::fixy::InitLoadCtx{::foundation::effects::testing::init()}, bench::perf_load_options());
    if (loaded.is_none()) {
        ::fixy::report(::fixy::Sink::Err, "steal_clock_read: the steal clock did not load (set CRUCIBLE_PERF_VERBOSE=1 "
                                          "for the log of the verifier)\n");
        return kExitNotLoaded;
    }
    crucible::perf::StealClock const clock = std::move(loaded).expect("the test above found the clock");
    // One read takes at most kStealClockMaxCpus cores, so a larger claim takes
    // some reads.
    std::size_t first = 0;
    while (first < cores.size()) {
        std::size_t const count = ::fixy::min(cores.size() - first, crucible::perf::kStealClockMaxCpus);
        ::fixy::Result<crucible::perf::StealReading, crucible::perf::StealReadError> const read =
            clock.read(::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                       cores.view().window(first, count).expect("the part lies in the claim"));
        bool const is_read = read.match(
            [](crucible::perf::StealReading const& reading) noexcept {
                for (crucible::perf::CoreSteal const& core : reading) {
                    print_core(core);
                }
                return true;
            },
            [](crucible::perf::StealReadError) noexcept {
                ::fixy::report(::fixy::Sink::Err, "steal_clock_read: the read of the steal clock failed\n");
                return false;
            });
        if (!is_read) return kExitReadFailed;
        first += count;
    }
    return kExitRead;
}
