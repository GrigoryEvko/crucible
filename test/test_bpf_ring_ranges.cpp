// The range of a ring sense holds each event that the process made, also the ones that its
// programs lost.
//
// Three senses count each system call with one program at its enter and one at its exit:
// lock_contention, syscall_latency and syscall_tp_btf.  The kernel can skip their programs
// while threads share a CPU.  So the test makes a storm of events on one CPU for each sense,
// and holds the range of count_since to the events that it made.  The plain count can be far
// too small there.
//
// The load needs CAP_BPF, CAP_PERFMON and CAP_DAC_READ_SEARCH.  A process without them ends
// with the exit code of a skip (skipped_test.h).

#include <crucible/perf/CountRange.h>
#include <crucible/perf/LockContention.h>
#include <crucible/perf/SyscallLatency.h>
#include <crucible/perf/SyscallTpBtf.h>
#include <crucible/perf/detail/BpfHub.h>
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Process.h>

#include "event_storm.h"
#include "perf_capabilities.h"
#include "sense_hub_rig.h"

#include <cstdint>

namespace {

using crucible::perf::CountRange;
using crucible::test::grant_startup;
using crucible::test::kMostEventsOfAWait;
using crucible::test::kStormThreads;
using crucible::test::kTest;

namespace perf = crucible::perf::detail;

// One futex wait that ends at once, because the word holds no 1.
void wait_one_time() noexcept {
    ::fixy::futex::FutexWord word{0};
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::futex::wait(kTest, word, 1).is_ok());
}

// One system call.
void make_one_call() noexcept { static_cast<void>(::fixy::process::current_process(kTest)); }

// Holds the range of sense to a storm of the events of make_event on one CPU.  extra is the
// most events that the threads of the storm make beside them.
template <class Sense, class MakeEvent>
void test_a_range_holds_a_storm(::fixy::TextView name, Sense const& sense, MakeEvent make_event,
                                std::uint64_t extra) noexcept {
    constexpr std::uint64_t kCalls = 4000;
    constexpr std::uint64_t kMade = kStormThreads * kCalls;
    auto const before = sense.snapshot();
    crucible::test::make_storm(kCalls, crucible::test::StormCpus::one, make_event);
    CountRange const range = sense.count_since(kTest, before).expect("the kernel tells the skipped runs");
    ::fixy::report(::fixy::Sink::Out, "  {}: made {}, range {} to {}\n", name, kMade, range.low, range.high);
    CRUCIBLE_TEST_ASSERT(kTest, range.low <= kMade + extra && range.high >= kMade);
}

// A thread makes fewer than 200 system calls for its own start and its end.
void test_the_ranges(perf::LoadFacts const& facts) noexcept {
    constexpr std::uint64_t kOfTheThreads = kStormThreads * 200;
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(grant_startup(), ::fixy::fs::RootPlan{});
    crucible::perf::LoadOptions const options{};
    crucible::perf::LockContention const locks =
        perf::load_lock_contention_against(grant_startup(), roots.ref(), facts, options).expect("the lock sense loads");
    test_a_range_holds_a_storm("lock_contention", locks, []() noexcept { wait_one_time(); }, kMostEventsOfAWait);
    crucible::perf::SyscallLatency const calls =
        perf::load_syscall_latency_against(grant_startup(), roots.ref(), facts, options)
            .expect("the latency sense loads");
    test_a_range_holds_a_storm("syscall_latency", calls, []() noexcept { make_one_call(); }, kOfTheThreads);
    crucible::perf::SyscallTpBtf const raw_calls =
        perf::load_syscall_tp_btf_against(grant_startup(), facts, options).expect("the raw latency sense loads");
    test_a_range_holds_a_storm("syscall_tp_btf", raw_calls, []() noexcept { make_one_call(); }, kOfTheThreads);
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_bpf_ring_ranges:\n");
    if (!crucible::test::can_load_bpf()) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the process lacks the rights of the load\n");
        return crucible::test::kSkippedExit;
    }
    perf::with_load_facts(grant_startup(), [](perf::LoadFacts const& facts) noexcept { test_the_ranges(facts); });
    ::fixy::check::pass(kTest, "test_bpf_ring_ranges: all PASSED\n");
    return 0;
}
