// The steal clock of the host: the load, a read of the CPUs of the process,
// a second read in which no CPU goes back, a CPU that the kernel does not
// have, a list that is too long, and a facade that was moved from.
//
// The facade loads only on an x86 KVM guest whose host shares steal time,
// with CAP_BPF and CAP_PERFMON.  On any other host, and in a process without
// the capabilities, the test prints one skip line and passes.

#include <crucible/perf/StealClock.h>

#include <cstdint>
#include <utility>
#include "perf_capabilities.h"
#include <crucible/warden/CpuTopology.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Hypervisor.h>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The helpers of the BPF arm.  A build with no BPF loads no facade, so it
// passes with no read and declares none of them.
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF

// The CPUs of one read of the test: the first four CPUs of the process.
using TestCpus = ::fixy::FixedList<::fixy::CpuIndex, 4>;

// True on a KVM guest whose host shares steal time.  The facts of a
// hypervisor come from CPUID, so a host that is no x86 host has none, and the
// record of steal time exists only on x86.
[[nodiscard]] bool is_kvm_with_steal_time() noexcept {
#if defined(__x86_64__)
    for (::foundation::os::HypervisorFacts const& facts : ::foundation::os::read_hypervisor_facts()) {
        for (::foundation::os::KvmFacts const& kvm : facts.kvm) {
            return kvm.features.named.test(::foundation::os::KvmFeature::steal_time);
        }
    }
#endif
    return false;
}

// The first four CPUs that the process may run on.
[[nodiscard]] TestCpus first_cpus() noexcept {
    TestCpus cpus{};
    constexpr ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    for (::fixy::AffinityMask const& allowed : crucible::warden::allowed_cpus(startup).ok()) {
        for (::fixy::CpuIndex const cpu : allowed) {
            if (cpus.append(cpu).is_err()) break;
        }
    }
    return cpus;
}

// The value of a CPU of a read that is whole, or none.
[[nodiscard]] ::fixy::Option<std::uint64_t> whole_steal(crucible::perf::CoreSteal const& core) noexcept {
    return core.steal().ok();
}

// One line on stderr, and the failing exit code.
[[nodiscard]] int fail(::fixy::TextView why) noexcept {
    ::fixy::report(::fixy::Sink::Err, "perf::StealClock: {}\n", why);
    return 1;
}

#endif

}  // namespace

int main() {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    if (!is_kvm_with_steal_time()) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] perf::load_steal_clock(): the host is no KVM guest with steal "
                                          "time, so the kernel shares no record of it\n");
        return crucible::test::kSkippedExit;
    }
    ::fixy::Option<crucible::perf::StealClock> loaded = crucible::perf::load_steal_clock(
        ::fixy::InitLoadCtx{::foundation::effects::testing::init()}, crucible::perf::kQuietLoad);
    if (loaded.is_none()) return crucible::test::verdict_of_no_load("perf::load_steal_clock()");
    crucible::perf::StealClock clock = std::move(loaded).expect("the test above found the clock");
    ::foundation::effects::cap::Nondet const nondet = kTest.cap().nondet;

    TestCpus const cpus = first_cpus();
    if (cpus.size() == 0) return fail("the process may run on no CPU");
    auto first = clock.read(cpus.view(), nondet);
    auto second = clock.read(cpus.view(), nondet);
    if (first.is_err() || second.is_err()) return fail("a read of the CPUs of the process failed");
    crucible::perf::StealReading const before = std::move(first).ok().expect("the test above found the read");
    crucible::perf::StealReading const after = std::move(second).ok().expect("the test above found the read");
    if (before.size() != cpus.size() || after.size() != cpus.size()) return fail("a read lost a CPU of its list");
    for (std::size_t place = 0; place < cpus.size(); ++place) {
        crucible::perf::CoreSteal const& was = *before.view().get(place).expect("the test above found the CPU");
        crucible::perf::CoreSteal const& now = *after.view().get(place).expect("the test above found the CPU");
        if (was.cpu != now.cpu || was.cpu != *cpus.view().get(place).expect("the test above found the CPU")) {
            return fail("a read gave its CPUs in another order than its list");
        }
        if (was.steal().is_err_and([](crucible::perf::StealCoreError error) noexcept {
                return error == crucible::perf::StealCoreError::no_cpu;
            })) {
            return fail("a CPU of the process read as a CPU that the kernel does not have");
        }
        for (std::uint64_t const old_ns : whole_steal(was)) {
            for (std::uint64_t const new_ns : whole_steal(now)) {
                if (new_ns < old_ns) return fail("the steal of a CPU went back between two reads");
            }
        }
    }

    // A CPU past each CPU of the kernel reads no_cpu.
    ::fixy::FixedList<::fixy::CpuIndex, 1> past{};
    (void)past.append(::fixy::CpuIndex{4000000U});
    auto missing = clock.read(past.view(), nondet);
    if (missing.is_err()) return fail("a read of a CPU that the kernel does not have failed as a whole");
    crucible::perf::StealReading const absent = std::move(missing).ok().expect("the test above found the read");
    if (absent.size() != 1
        || !absent.view()
                .get(0)
                .expect("the test above found the CPU")
                ->steal()
                .is_err_and([](crucible::perf::StealCoreError error) noexcept {
                    return error == crucible::perf::StealCoreError::no_cpu;
                })) {
        return fail("a CPU that the kernel does not have did not read no_cpu");
    }

    // A list longer than kStealClockMaxCpus is refused whole.
    ::fixy::FixedList<::fixy::CpuIndex, crucible::perf::kStealClockMaxCpus + 1> many{};
    for (std::size_t count = 0; count <= crucible::perf::kStealClockMaxCpus; ++count) {
        (void)many.append(*cpus.view().get(0).expect("the test above found a CPU"));
    }
    if (!clock.read(many.view(), nondet).is_err_and([](crucible::perf::StealReadError error) noexcept {
            return error == crucible::perf::StealReadError::too_many_cpus;
        })) {
        return fail("a list of more than kStealClockMaxCpus CPUs was not refused");
    }

    // A facade that was moved from reads moved_from.
    crucible::perf::StealClock moved_into = std::move(clock);
    if (!clock.read(cpus.view(), nondet).is_err_and([](crucible::perf::StealReadError error) noexcept {
            return error == crucible::perf::StealReadError::moved_from;
        })) {
        return fail("a facade that was moved from gave a read");
    }
    if (moved_into.read(cpus.view(), nondet).is_err()) return fail("the facade that a move made gave no read");
    ::fixy::check::pass(kTest, "perf::StealClock smoke OK\n");
    return 0;
#else
    return crucible::test::verdict_of_no_substrate("perf::load_steal_clock()");
#endif
}
