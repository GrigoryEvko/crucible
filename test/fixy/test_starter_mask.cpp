// The mask of a starter during its starts, on a kernel of the test
// (fixy/os/StarterMask.h).
//
// The kernel of the test keeps the mask that a thread asked for apart from the cpuset of
// the process, as Linux does.  So a case can change the cpuset between two starts and after
// the last one, which no program can do to itself on a real host.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/CpuList.h>
#include <fixy/os/StarterMask.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
using ::foundation::algebra::lattices::AffinityLattice;
using ::foundation::algebra::lattices::AffinityMask;
using ::fixy::thread::BeginCpus;
using ::fixy::thread::StarterMask;
using ::fixy::thread::take_mask_back;
using ::fixy::thread::ThreadPlace;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

[[nodiscard]] AffinityMask mask(::fixy::TextView list) {
    return ::fixy::topology::parse_cpu_list(list).expect("a list of the test names CPUs of a mask");
}

// A kernel with one thread.
class TestKernel {
public:
    // The CPUs of the process.  Each CPU, for a thread that asked for none.
    AffinityMask cpuset{};
    AffinityMask asked = AffinityLattice::top();
    std::uint32_t calls = 0;

    // The CPUs where the thread runs, as Linux gives them: the CPUs that it asked for, or the
    // whole cpuset when it holds none of them.
    [[nodiscard]] AffinityMask cpus_of_thread() const noexcept {
        AffinityMask const both = AffinityLattice::meet(asked, cpuset);
        return both.is_empty() ? cpuset : both;
    }

    // The door.
    [[nodiscard]] AffinityMask read() noexcept {
        ++calls;
        return cpus_of_thread();
    }
    [[nodiscard]] bool try_set(AffinityMask const& cpus) noexcept {
        ++calls;
        if (AffinityLattice::meet(cpus, cpuset).is_empty()) return false;
        asked = cpus;
        return true;
    }
};

[[nodiscard]] ThreadPlace place_on(::fixy::TextView cpus, ::fixy::TextView allowed) {
    ThreadPlace place{};
    place.cpus = mask(cpus);
    place.allowed = mask(allowed);
    return place;
}

// The begin CPUs of a starter on the CPU 0: four cores near it, and eight CPUs of its node.
[[nodiscard]] ::fixy::Option<BeginCpus> begin_near_cpu_0(::fixy::TextView allowed) {
    return ::fixy::some(BeginCpus{.allowed = mask(allowed), .near = mask("0-3"), .near_cores = 4, .node = mask("0-7")});
}

// The starter and a thread with no place follow the cpuset when it grows, for each order of
// the threads of the call.
void test_masks_follow_the_cpuset() {
    ThreadPlace const place = place_on("0-3", "0-15");
    for (bool const is_silent_last : ::fixy::FixedArray<bool, 2>{true, false}) {
        TestKernel kernel{};
        kernel.cpuset = mask("0-15");
        TestKernel silent{};
        {
            StarterMask starter{kernel, nullptr, ::fixy::none};
            if (!is_silent_last) {
                CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(nullptr).is_empty());
                silent = kernel;
            }
            CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(&place).is_empty());
            CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-3"));
            CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(&place).is_empty());
            if (is_silent_last) {
                CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(nullptr).is_empty());
                silent = kernel;
            }
        }
        CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-15"));
        CRUCIBLE_TEST_ASSERT(kTest, silent.cpus_of_thread() == mask("0-15"));
        kernel.cpuset = mask("0-31");
        silent.cpuset = mask("0-31");
        CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-31"));
        CRUCIBLE_TEST_ASSERT(kTest, silent.cpus_of_thread() == mask("0-31"));
    }
    ::fixy::check::pass(kTest, "  a starter and a thread with no place follow a cpuset that grows\n");
}

// A starter with fewer CPUs than the cpuset gets exactly these CPUs back.
void test_narrow_starter_keeps_its_cpus() {
    ThreadPlace const place = place_on("0-3", "0-7");
    TestKernel kernel{};
    kernel.cpuset = mask("0-15");
    kernel.asked = mask("0-7");
    {
        StarterMask starter{kernel, nullptr, ::fixy::none};
        CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(&place).is_empty());
        CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(nullptr).is_empty());
        CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-7"));
    }
    kernel.cpuset = mask("0-31");
    CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-7"));
    ::fixy::check::pass(kTest, "  a starter with some CPUs of the cpuset gets them back\n");
}

// The kernel refuses the mask of the second thread, because its CPUs left the cpuset.  The
// thread then has the CPUs of the starter, and not the ones of the thread before it.
void test_refused_mask_gives_the_cpus_of_the_starter() {
    ThreadPlace const first = place_on("0-3", "0-15");
    ThreadPlace const second = place_on("8-11", "0-15");
    TestKernel kernel{};
    kernel.cpuset = mask("0-15");
    {
        StarterMask starter{kernel, nullptr, ::fixy::none};
        CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(&first).is_empty());
        kernel.cpuset = mask("0-7");
        CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(&second).is_empty());
        CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-7"));
        CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(&first).is_empty());
        CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-3"));
    }
    CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-7"));
    ::fixy::check::pass(kTest, "  a refused mask gives the thread the CPUs of its starter\n");
}

// A starter with a place gives a thread with no place the CPUs of the first starter, and it
// has the CPUs of its place after the starts.
void test_starter_with_a_place() {
    ThreadPlace const own = place_on("0-3", "0-15");
    ThreadPlace const next = place_on("8-11", "0-15");
    TestKernel kernel{};
    kernel.cpuset = mask("0-15");
    kernel.asked = own.cpus;
    {
        StarterMask starter{kernel, &own, ::fixy::none};
        CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(nullptr).is_empty());
        CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-15"));
        CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(&next).is_empty());
        CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("8-11"));
    }
    CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-3"));
    ::fixy::check::pass(kTest, "  a starter with a place widens its threads and keeps its place\n");
}

// The first threads begin on the cores near the starter, and the rest on its node.  Each of
// them gets the mask that it takes when it runs, and that mask follows the cpuset.
void test_threads_begin_near_the_starter() {
    TestKernel kernel{};
    kernel.cpuset = mask("0-15");
    {
        StarterMask starter{kernel, nullptr, begin_near_cpu_0("0-15")};
        for (std::uint32_t started = 0; started < 6; ++started) {
            AffinityMask const own = starter.take_cpus_of(nullptr);
            CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == (started < 4 ? mask("0-3") : mask("0-7")));
            CRUCIBLE_TEST_ASSERT(kTest, own == mask("0-15"));
            TestKernel thread = kernel;
            take_mask_back(thread, own);
            thread.cpuset = mask("0-31");
            CRUCIBLE_TEST_ASSERT(kTest, thread.cpus_of_thread() == mask("0-31"));
        }
    }
    kernel.cpuset = mask("0-31");
    CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-31"));
    ::fixy::check::pass(kTest, "  the threads begin near the starter and then follow the cpuset\n");
}

// The CPUs near the starter leave the cpuset before the start.  The thread then starts with
// each CPU of the starter, and it has no mask to take.
void test_refused_begin_gives_the_cpus_of_the_starter() {
    TestKernel kernel{};
    kernel.cpuset = mask("8-15");
    StarterMask starter{kernel, nullptr, begin_near_cpu_0("0-15")};
    CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(nullptr).is_empty());
    CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("8-15"));
    ::fixy::check::pass(kTest, "  a refused begin gives the thread the CPUs of its starter\n");
}

// A starter with a place starts a thread with no place on the CPUs near it, and the thread
// then takes the CPUs of the first starter.
void test_begin_near_a_starter_with_a_place() {
    ThreadPlace const own = place_on("0-3", "0-15");
    TestKernel kernel{};
    kernel.cpuset = mask("0-15");
    kernel.asked = own.cpus;
    {
        StarterMask starter{kernel, &own, begin_near_cpu_0("0-15")};
        CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(nullptr) == mask("0-15"));
        CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-3"));
    }
    CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-3"));
    ::fixy::check::pass(kTest, "  a thread begins near a starter with a place and gets the wide mask\n");
}

// The starts of threads with no place cost no call before the load of the host facts, and
// on a host whose CPUs are all near the starter.
void test_silent_starts_cost_nothing() {
    TestKernel kernel{};
    kernel.cpuset = mask("0-3");
    ThreadPlace const none{};
    {
        StarterMask starter{kernel, nullptr, ::fixy::none};
        CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(nullptr).is_empty());
        CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(&none).is_empty());
    }
    {
        StarterMask starter{kernel, nullptr, begin_near_cpu_0("0-3")};
        CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(nullptr).is_empty());
        CRUCIBLE_TEST_ASSERT(kTest, starter.take_cpus_of(&none).is_empty());
    }
    CRUCIBLE_TEST_ASSERT(kTest, kernel.calls == 0);
    ::fixy::check::pass(kTest, "  a call with no place reads and changes no mask\n");
}

}  // namespace

int main() {
    test_masks_follow_the_cpuset();
    test_narrow_starter_keeps_its_cpus();
    test_refused_mask_gives_the_cpus_of_the_starter();
    test_starter_with_a_place();
    test_threads_begin_near_the_starter();
    test_refused_begin_gives_the_cpus_of_the_starter();
    test_begin_near_a_starter_with_a_place();
    test_silent_starts_cost_nothing();
    ::fixy::check::pass(kTest, "test_starter_mask passed\n");
    return 0;
}
