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
using ::fixy::thread::StarterMask;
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

// The starter and a thread with no place follow the cpuset when it grows, for each order of
// the threads of the call.
void test_masks_follow_the_cpuset() {
    ThreadPlace const place = place_on("0-3", "0-15");
    for (bool const is_silent_last : ::fixy::FixedArray<bool, 2>{true, false}) {
        TestKernel kernel{};
        kernel.cpuset = mask("0-15");
        TestKernel silent{};
        {
            StarterMask starter{kernel, nullptr};
            if (!is_silent_last) {
                starter.take_cpus_of(nullptr);
                silent = kernel;
            }
            starter.take_cpus_of(&place);
            CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-3"));
            starter.take_cpus_of(&place);
            if (is_silent_last) {
                starter.take_cpus_of(nullptr);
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
        StarterMask starter{kernel, nullptr};
        starter.take_cpus_of(&place);
        starter.take_cpus_of(nullptr);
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
        StarterMask starter{kernel, nullptr};
        starter.take_cpus_of(&first);
        kernel.cpuset = mask("0-7");
        starter.take_cpus_of(&second);
        CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-7"));
        starter.take_cpus_of(&first);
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
        StarterMask starter{kernel, &own};
        starter.take_cpus_of(nullptr);
        CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-15"));
        starter.take_cpus_of(&next);
        CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("8-11"));
    }
    CRUCIBLE_TEST_ASSERT(kTest, kernel.cpus_of_thread() == mask("0-3"));
    ::fixy::check::pass(kTest, "  a starter with a place widens its threads and keeps its place\n");
}

// The starts of threads with no place cost no call.
void test_silent_starts_cost_nothing() {
    TestKernel kernel{};
    kernel.cpuset = mask("0-15");
    {
        StarterMask starter{kernel, nullptr};
        ThreadPlace const none{};
        starter.take_cpus_of(nullptr);
        starter.take_cpus_of(&none);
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
    test_silent_starts_cost_nothing();
    ::fixy::check::pass(kTest, "test_starter_mask passed\n");
    return 0;
}
