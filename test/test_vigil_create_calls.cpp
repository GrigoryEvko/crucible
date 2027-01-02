// The count of the system calls that the thread of a program makes in the create of its
// first session and of a later one.
//
// A create runs on the thread of the program, so each call there delays the first op of
// the model.  A traced child loads the topology, creates a Vigil, ends it and creates one
// more, with a call of getpid between two steps.  The parent counts the calls of each step.
// The first create loads the facts of the host, whose files follow from the host, so its
// bound is the count of the load beside it and a fixed count for the rest.  The bound of a
// load stands in test/fixy/test_topology_load_calls.cpp.  The tracer sees the thread of the
// program alone, and the threads of the pipeline make their calls beside it.  The test reads
// no clock.

#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/Topology.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include "fixy/child_probe.h"

#include <cstddef>
#include <utility>

namespace {

namespace fp = ::fixy::process;
using child_probe::kGetpidNumber;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The child makes some thousand calls, so the limit only ends a child that stands.
constexpr fp::WaitLimit kLimit{60000};

// The calls that make the first pages of the metadata log, one for each part, with a gap
// between two of them for the other threads that map (MetaLog).
constexpr std::size_t kPartsOfTheLog = 64;

// The most calls of a later create: the first pages of the log, the maps and the policies
// of the buffers, and the start of a thread.  A sanitizer adds about 20 for the thread.
constexpr std::size_t kMostOfALaterCreate = kPartsOfTheLog + 96;

// The most calls of a first create past the ones of one load of the topology: a later
// create, the profile of the host, the start of the heap and the first map of the ring.
constexpr std::size_t kMostPastTheLoad = kMostOfALaterCreate + 32;

// The calls of each step of the child.
struct CallsOfSteps {
    std::size_t load = 0;
    std::size_t first_create = 0;
    std::size_t later_create = 0;
};

// The steps of the child, each between two calls of getpid.
void run_steps() {
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    auto const mark = []() noexcept { static_cast<void>(fp::current_process(kTest)); };
    mark();
    bool const has_sysfs =
        ::fixy::topology::Topology::load(startup).source() == ::fixy::topology::Topology::Source::Sysfs;
    mark();
    {
        crucible::Vigil const first = crucible::mint_vigil(startup, {});
        mark();
        static_cast<void>(first);
    }
    mark();
    {
        crucible::Vigil const later = crucible::mint_vigil(startup, {});
        mark();
        static_cast<void>(later);
    }
    fp::exit_now(kTest, has_sysfs ? 0 : 1);
}

// The calls of each step, or none on a host that refuses the trace, such as the emulator of
// a cross build.
[[nodiscard]] ::fixy::Option<CallsOfSteps> count_calls_of_steps() {
    ::fixy::Result<fp::TracedChild, ::foundation::os::Errno> started =
        fp::spawn_traced_child(kTest, fp::TracedMemory::sealed, [] noexcept { run_steps(); });
    if (started.is_err() && started.err().value_or(::foundation::os::Errno::eio) == ::foundation::os::Errno::eperm) {
        return ::fixy::none;
    }
    fp::TracedChild child = std::move(started).expect("the test starts a traced child");
    std::size_t marks = 0;
    CallsOfSteps calls{};
    auto const count_entry = [&marks, &calls](fp::SyscallEntry const& entry) noexcept {
        if (entry.number() == kGetpidNumber) {
            ++marks;
        } else if (marks == 1) {
            ++calls.load;
        } else if (marks == 2) {
            ++calls.first_create;
        } else if (marks == 4) {
            ++calls.later_create;
        }
    };
    auto const visit = [&count_entry](fp::SyscallStop const& stop) noexcept {
        stop.match(count_entry, [](fp::SyscallExit const&) noexcept {});
    };
    fp::ChildReport const report =
        fp::trace_within(std::move(child), kLimit, visit).expect("the test traces its child");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(kTest, marks == 5);
    return ::fixy::Option<CallsOfSteps>::some(calls);
}

void test_the_creates_make_few_calls() {
    count_calls_of_steps().match(
        [](CallsOfSteps calls) {
            ::fixy::report(::fixy::Sink::Err, "  one load {}, a first create {}, a later create {} system calls\n",
                           calls.load, calls.first_create, calls.later_create);
            // A count of zero is a trace that saw nothing, and it proves nothing.
            CRUCIBLE_TEST_ASSERT(kTest, calls.load != 0 && calls.first_create != 0 && calls.later_create != 0);
            CRUCIBLE_TEST_ASSERT(kTest, calls.first_create <= calls.load + kMostPastTheLoad);
            CRUCIBLE_TEST_ASSERT(kTest, calls.later_create <= kMostOfALaterCreate);
        },
        [] { ::fixy::check::pass(kTest, "  [skipped] the host refuses the trace of a child\n"); });
}

}  // namespace

int main() {
    test_the_creates_make_few_calls();
    ::fixy::check::pass(kTest, "test_vigil_create_calls: ALL PASSED\n");
    return 0;
}
