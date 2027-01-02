// The handles of the sense hub: a start and an end on a thread
// (crucible/perf/SenseHubStart.h).
//
//   1. The wait for a start gives the hub that a load gives, and the end closes it.
//   2. The two threads of a start widen no range.
//   3. An end does not keep its caller, for a start and for a hub, and it leaves no program.
//   4. A child of a fork gets no hub from a handle of its parent, and it does not wait.
//   5. A child of a fork keeps no attach of a hub.
//   6. Two hubs come up at one time, on one thread and on two.
//
// The kernel closes a program with its last descriptor.  So the count of the open
// descriptors of the process tells that a handle left nothing.
//
// The load needs CAP_BPF, CAP_PERFMON and CAP_DAC_READ_SEARCH.  A process without
// them ends with the exit code of a skip (skipped_test.h).

#include <crucible/perf/ProcText.h>
#include <crucible/perf/SenseHub.h>
#include <crucible/perf/SenseHubStart.h>
#include <crucible/perf/detail/BpfHub.h>
#include <crucible/perf/detail/BpfObjects.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Process.h>
#include <foundation/Linear.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/File.h>
#include <foundation/os/PathText.h>

#include "fixy/copy_fork.h"
#include "perf_capabilities.h"
#include "sense_hub_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test {

// The tag of the mapping of the counters that two threads map.  It has one name in the
// process, so it stands outside the unnamed namespace.
struct HubCountersTag final {};

}  // namespace crucible::test

namespace {

namespace perf = crucible::perf::detail;

using crucible::perf::EndingSenseHub;
using crucible::perf::HubGroup;
using crucible::perf::HubWindow;
using crucible::perf::SenseHub;
using crucible::perf::StartingSenseHub;
using crucible::perf::SystemCallForm;
using crucible::perf::detail::LoadFacts;
using crucible::test::CopyFork;
using crucible::test::count_over;
using crucible::test::grant_startup;
using crucible::test::HubCountersTag;
using crucible::test::kTest;

// The open descriptors of the process, with the one of the listing.
[[nodiscard]] std::size_t count_open_descriptors() noexcept {
    auto const caps = kTest.cap();
    std::size_t count = 0;
    auto count_entry = [&count](::foundation::os::DirectoryEntry const&) noexcept {
        ++count;
        return ::foundation::os::Visit::proceed;
    };
    auto const listed =
        ::foundation::os::for_each_entry(caps.io, caps.block, caps.nondet, "/proc/self/fd", count_entry);
    CRUCIBLE_TEST_ASSERT(kTest, listed.is_ok());
    return count;
}

// A start whose attach runs on a thread, with no line on stderr.
[[nodiscard]] StartingSenseHub start_a_hub(::foundation::os::RootSet const& roots) noexcept {
    crucible::perf::LoadOptions options = crucible::perf::kStartOptions;
    options.reports = crucible::perf::LoadReports::none;
    return crucible::perf::start_sense_hub(grant_startup(), roots.ref(), options).expect("the hub starts");
}

// The hub of a start, after the wait for its attach.
[[nodiscard]] SenseHub start_and_wait(::foundation::os::RootSet const& roots) noexcept {
    return start_a_hub(roots).wait(grant_startup(), roots.ref()).expect("the kernel attaches the programs");
}

// The hub counts each read of this thread.
void test_a_hub_counts_the_reads(SenseHub const& hub) noexcept {
    constexpr std::uint64_t kReads = 1000;
    HubWindow const window = count_over(hub, []() noexcept {
        auto const caps = kTest.cap();
        for (std::uint64_t read = 0; read < kReads; ++read) {
            ::fixy::FixedText<4096> text{};
            CRUCIBLE_TEST_ASSERT(kTest,
                                 ::foundation::os::read_file(caps.io, caps.block, "/proc/self/stat", text).is_ok());
        }
    });
    crucible::test::expect_made("own reads", hub, window,
                                crucible::test::Made{crucible::perf::IO_READ_OPS, kReads, kReads});
}

// The wait for a start gives the hub that a load gives: it has the traced functions where the
// kernel has them, each program is attached, and it counts the calls of this process.  The
// end on a thread closes each descriptor of the hub.
void test_a_start_gives_the_hub_of_a_load(LoadFacts const& facts, ::foundation::os::RootSet const& roots) noexcept {
    std::size_t const before = count_open_descriptors();
    SenseHub hub = start_and_wait(roots);
    bool const has_traced = crucible::test::has_form(facts, SystemCallForm::traced_functions);
    CRUCIBLE_TEST_ASSERT(
        kTest, hub.system_call_form()
                   == ::fixy::some(has_traced ? SystemCallForm::traced_functions : SystemCallForm::tracepoints));
    CRUCIBLE_TEST_ASSERT(kTest, hub.attach_failures().value() == 0 && hub.attached_programs().value() != 0);
    CRUCIBLE_TEST_ASSERT(kTest, count_open_descriptors() > before);
    test_a_hub_counts_the_reads(hub);
    EndingSenseHub ending = crucible::perf::end_sense_hub(grant_startup(), std::move(hub));
    while (!ending.has_ended())
        CRUCIBLE_SPIN_PAUSE;
    std::move(ending).wait();
    CRUCIBLE_TEST_ASSERT(kTest, count_open_descriptors() == before);
}

// The two threads of a start, the one that attaches and the one that waits, end their calls
// before the hub is there.  So they widen no range, and a process with no other thread has an
// exact count of its futex waits.  A busy host can skip a run of a program, so one exact hub
// of some is the proof.
void test_the_threads_of_a_start_widen_nothing(::foundation::os::RootSet const& roots) noexcept {
    constexpr int kMostStarts = 8;
    bool has_exact_hub = false;
    for (int start = 0; start < kMostStarts && !has_exact_hub; ++start) {
        SenseHub const hub = start_and_wait(roots);
        HubWindow const window = count_over(hub, []() noexcept {});
        has_exact_hub = crucible::test::skipped_of(window.skipped, HubGroup::futexes) == 0;
    }
    CRUCIBLE_TEST_ASSERT(kTest, has_exact_hub);
}

// True when the caller of end goes on while the thread still closes the hub.  The thread works
// for tens of milliseconds.  A busy host can hold the caller back for that time, so one such
// end of some is the proof.  The wait for each end leaves no descriptor.
template <class End>
[[nodiscard]] bool keeps_no_caller(End const& end) noexcept {
    constexpr int kMostEnds = 8;
    std::size_t const before = count_open_descriptors();
    bool has_gone_on = false;
    for (int turn = 0; turn < kMostEnds && !has_gone_on; ++turn) {
        EndingSenseHub ending = end();
        has_gone_on = !ending.has_ended();
        std::move(ending).wait();
        CRUCIBLE_TEST_ASSERT(kTest, count_open_descriptors() == before);
    }
    return has_gone_on;
}

// An end does not keep its caller: the end of a start during its attach, of a start whose hub
// is there, and of a hub.  A moved handle keeps its thread.
void test_an_end_keeps_no_caller(::foundation::os::RootSet const& roots) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, keeps_no_caller([&roots]() noexcept { return start_a_hub(roots).end(); }));
    CRUCIBLE_TEST_ASSERT(kTest, keeps_no_caller([&roots]() noexcept {
                             StartingSenseHub first = start_a_hub(roots);
                             StartingSenseHub moved{std::move(first)};
                             while (!moved.has_ended())
                                 CRUCIBLE_SPIN_PAUSE;
                             return std::move(moved).end();
                         }));
    CRUCIBLE_TEST_ASSERT(kTest, keeps_no_caller([&roots]() noexcept {
                             return crucible::perf::end_sense_hub(grant_startup(), start_and_wait(roots));
                         }));
}

// Two starts end at one time, and no descriptor stays open.
void test_two_starts_end_at_one_time(::foundation::os::RootSet const& roots) noexcept {
    std::size_t const before = count_open_descriptors();
    EndingSenseHub first = start_a_hub(roots).end();
    EndingSenseHub second = start_a_hub(roots).end();
    std::move(second).wait();
    std::move(first).wait();
    CRUCIBLE_TEST_ASSERT(kTest, count_open_descriptors() == before);
}

// An owner that ends with a start in it, and the end of its scope is its door.
struct[[= ::foundation::linear::scope_end_door{}]] OwnerOfAStart final {
    StartingSenseHub starting;
};

// A start that no door ended closes its hub, and the end of its owner waits for that.
void test_the_end_of_an_owner_closes_its_start(::foundation::os::RootSet const& roots) noexcept {
    std::size_t const before = count_open_descriptors();
    { OwnerOfAStart const owner{start_a_hub(roots)}; }
    CRUCIBLE_TEST_ASSERT(kTest, count_open_descriptors() == before);
}

// The thread of a start runs only in the parent.  A child gets no hub from its copy of the
// handle and does not wait, during the attach and after it.  The parent still gets its hub.
void test_a_child_gets_no_hub_of_a_start(::foundation::os::RootSet const& roots) noexcept {
    std::size_t const before = count_open_descriptors();
    for (bool const is_attached : ::fixy::FixedArray<bool, 2>{false, true}) {
        StartingSenseHub starting = start_a_hub(roots);
        while (is_attached && !starting.has_ended())
            CRUCIBLE_SPIN_PAUSE;
        CopyFork const forked = CopyFork::here();
        if (forked.is_child()) {
            CRUCIBLE_TEST_ASSERT(kTest, starting.has_ended());
            CRUCIBLE_TEST_ASSERT(kTest, std::move(starting).wait(grant_startup(), roots.ref()).is_none());
            return CopyFork::end_child<void>();
        }
        CRUCIBLE_TEST_ASSERT(kTest, forked.has_child_ended_well());
        SenseHub hub =
            std::move(starting).wait(grant_startup(), roots.ref()).expect("the kernel attaches the programs");
        crucible::perf::end_sense_hub(grant_startup(), std::move(hub)).wait();
        CRUCIBLE_TEST_ASSERT(kTest, count_open_descriptors() == before);
    }
}

// The open links of the process, which are the attaches of a hub with the traced functions.
// The kernel tells the id of a link in the file of its descriptor.
[[nodiscard]] std::size_t count_open_links() noexcept {
    auto const caps = kTest.cap();
    std::size_t count = 0;
    auto count_link = [&count, &caps](::foundation::os::DirectoryEntry const& entry) noexcept {
        ::foundation::os::AbsolutePathText<64> path{"/proc/self/fdinfo/"};
        ::fixy::FixedText<1024> text{};
        bool const is_read = path.append(entry.name().c_text()).is_ok()
                          && ::foundation::os::read_file(caps.io, caps.block, path.c_text(), text).is_ok();
        if (is_read && crucible::perf::proc_text::count_of_line(text.view(), "link_id:").is_some()) ++count;
        return ::foundation::os::Visit::proceed;
    };
    auto const listed =
        ::foundation::os::for_each_entry(caps.io, caps.block, caps.nondet, "/proc/self/fdinfo", count_link);
    CRUCIBLE_TEST_ASSERT(kTest, listed.is_ok());
    return count;
}

// Forks a child that holds most links of its parent or fewer.
void expect_links_in_a_child(std::size_t most) noexcept {
    auto child = ::fixy::process::spawn_child(
        kTest, [most]() noexcept { CRUCIBLE_TEST_ASSERT(kTest, count_open_links() <= most); });
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(std::move(child).expect("the child starts")).expect("the child ends");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
}

// A child of a fork keeps no attach of a hub, so the end of the hub in the parent ends each
// program while the child lives on.  The thread of a start or of an end works on one attach at
// a time.  A fork between the open of that one and its entry in the table of the unshared
// handles leaves it in the child (fixy/os/UnsharedHandle.h), so one is the bound there.
void test_a_child_keeps_no_attach(LoadFacts const& facts, ::foundation::os::RootSet const& roots) noexcept {
    // The attaches of the tracepoints are events, and the kernel tells no link for them.
    if (!crucible::test::has_form(facts, SystemCallForm::traced_functions)) return;
    std::size_t const before = count_open_descriptors();
    StartingSenseHub starting = start_a_hub(roots);
    while (count_open_links() < 4 && !starting.has_ended())
        CRUCIBLE_SPIN_PAUSE;
    CRUCIBLE_TEST_ASSERT(kTest, count_open_links() >= 4);
    expect_links_in_a_child(1);
    SenseHub hub = std::move(starting).wait(grant_startup(), roots.ref()).expect("the kernel attaches the programs");
    expect_links_in_a_child(0);
    EndingSenseHub ending = crucible::perf::end_sense_hub(grant_startup(), std::move(hub));
    expect_links_in_a_child(1);
    std::move(ending).wait();
    CRUCIBLE_TEST_ASSERT(kTest, count_open_descriptors() == before);
}

// The threads of map_the_counters_beside_another that are about to map.
constinit ::fixy::Atomic<std::uint32_t> mappers_arrived{0};

// Loads the object of the hub with no attach, waits for a second thread that did the same, and
// then maps the counters many times beside it.  True when each map came up.
[[nodiscard]] bool map_the_counters_beside_another() noexcept {
    constexpr int kMaps = 1000;
    perf::LoadSpec const spec{.facade = "the counters beside another thread", .bytecode = perf::sense_hub_bpf_object()};
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(grant_startup(), ::fixy::fs::RootPlan{});
    return perf::with_load_facts(grant_startup(), [&spec, &roots](LoadFacts const& facts) noexcept {
        perf::BpfObject<64> object{};
        bool are_mapped = object.open_and_load(grant_startup(), roots.ref(), facts, spec);
        static_cast<void>(mappers_arrived.fetch_add_acq_rel(1));
        while (mappers_arrived.load_acquire() != 2)
            CRUCIBLE_SPIN_PAUSE;
        for (int map = 0; map < kMaps && are_mapped; ++map) {
            are_mapped =
                perf::map_array<HubCountersTag>(grant_startup(), object, spec, "counters",
                                                ::fixy::ByteCount{crucible::perf::NUM_COUNTERS * sizeof(std::uint64_t)})
                    .is_some();
        }
        return are_mapped;
    });
}

// Two loads of one facade map at one time, on two threads.
void test_two_threads_map_the_counters() noexcept {
    ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
    mappers_arrived.store_release(0);
    auto const start = [&background]() noexcept {
        return ::fixy::thread::mint_owned_thread(background, ::fixy::thread::ThreadOptions{},
                                                 []() noexcept { return map_the_counters_beside_another(); })
            .expect("the thread starts");
    };
    ::fixy::thread::ValueThread<bool> first = start();
    ::fixy::thread::ValueThread<bool> second = start();
    bool const has_first = std::move(first).join();
    bool const has_second = std::move(second).join();
    CRUCIBLE_TEST_ASSERT(kTest, has_first && has_second);
}

// One thread loads a hub while its start still attaches another one, and both come up.
void test_a_load_beside_a_start(::foundation::os::RootSet const& roots) noexcept {
    std::size_t const before = count_open_descriptors();
    {
        StartingSenseHub starting = start_a_hub(roots);
        ::fixy::Option<SenseHub> const loaded = crucible::perf::load_sense_hub(grant_startup(), roots.ref());
        ::fixy::Option<SenseHub> const started = std::move(starting).wait(grant_startup(), roots.ref());
        CRUCIBLE_TEST_ASSERT(kTest, loaded.is_some() && started.is_some());
    }
    CRUCIBLE_TEST_ASSERT(kTest, count_open_descriptors() == before);
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_bpf_hub_handles:\n");
    if (!crucible::test::can_load_bpf()) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the process lacks the rights of the load\n");
        return crucible::test::kSkippedExit;
    }
    crucible::perf::detail::with_load_facts(grant_startup(), [](LoadFacts const& facts) noexcept {
        ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(grant_startup(), ::fixy::fs::RootPlan{});
        test_a_start_gives_the_hub_of_a_load(facts, roots);
        test_the_threads_of_a_start_widen_nothing(roots);
        test_an_end_keeps_no_caller(roots);
        test_two_starts_end_at_one_time(roots);
        test_the_end_of_an_owner_closes_its_start(roots);
        test_a_child_gets_no_hub_of_a_start(roots);
        test_a_child_keeps_no_attach(facts, roots);
        test_two_threads_map_the_counters();
        test_a_load_beside_a_start(roots);
    });
    ::fixy::check::pass(kTest, "test_bpf_hub_handles: all PASSED\n");
    return 0;
}
