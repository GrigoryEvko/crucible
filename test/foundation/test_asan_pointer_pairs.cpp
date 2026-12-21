// Tests of the pointer pair checks of AddressSanitizer.
//
// The language defines the difference of two addresses, and their order,
// only for two addresses in one array.  The default preset compiles each
// unit with -fsanitize=pointer-compare,pointer-subtract, so each such
// operation first calls the runtime of AddressSanitizer.  The run-time option
// detect_invalid_pointer_pairs=2 arms that call.  The test launcher gives it
// to each test (utils/assay/loop/teststep.py, the environment), and the hook
// of src/foundation/os/Heap.cpp gives it to each program that links the heap
// door, as this test does.  So the test also passes in a run with no option
// in the environment.  With no flag or no option, the operation gives a
// number and no report.
//
// Each case runs in a child process.  The runtime ends the child with an exit
// code, not with SIGABRT, so the test reads the report of the child door and
// does not call expect_dies.  A child that subtracts or compares the
// addresses of two arrays must end with the report.  The control child does
// the two operations inside one array, and it must end with the exit code 0
// and no report.  test/foundation/CMakeLists.txt adds this test only to a
// build with AddressSanitizer.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/Index.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

namespace {

using ::fixy::TestRunnerCtx;
using ::foundation::core::FixedArray;
using ::foundation::core::HeapArray;
using ::foundation::core::index;
using ::foundation::core::mint_heap_array;

// The head line of the report of the runtime.
constexpr ::foundation::core::TextView kReport{"AddressSanitizer: invalid-pointer-pair"};

// Runs body in a child, and gives the report of the child door.
template <typename Body>
[[nodiscard]] ::fixy::process::ChildReport run_in_child(TestRunnerCtx const& test, Body&& body) {
    return ::fixy::process::wait(
               ::fixy::process::spawn_child(test, std::forward<Body>(body)).expect("the test starts a child"))
        .expect("the test waits for its child");
}

[[nodiscard]] bool is_reported(::fixy::process::ChildReport const& report) noexcept {
    return ::foundation::core::find(report.output(), kReport).is_some();
}

// Tells whether the child ended with the report of the runtime.  For a child
// that did not, it writes the output of the child, which holds the number
// that the operation gave.
[[nodiscard]] bool has_ended_with_report(::fixy::process::ChildReport const& report) noexcept {
    bool const is_caught = !report.is_exit_with(0) && is_reported(report);
    if (!is_caught) {
        ::foundation::core::report(::foundation::core::Sink::Err, "the child ended with no report, and it wrote: {}\n",
                                   report.output());
    }
    return is_caught;
}

// A subtraction of the addresses of two arrays ends the child with the report.
void test_a_subtraction_across_two_arrays_is_reported(TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report = run_in_child(test, [] noexcept {
        FixedArray<int, 4> const left{1, 2, 3, 4};
        FixedArray<int, 4> const right{5, 6, 7, 8};
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[child-makes-pair]: the child makes the pair that the sanitizer must report")
        std::ptrdiff_t const gap = &right.at(index<0>()) - &left.at(index<0>());
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        ::foundation::core::report(::foundation::core::Sink::Err, "the subtraction across two arrays gave {}\n", gap);
    });
    CRUCIBLE_TEST_ASSERT(test, has_ended_with_report(report));
}

// A compare of the order of the addresses of two arrays ends the child with
// the report.
void test_a_compare_across_two_arrays_is_reported(TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report = run_in_child(test, [] noexcept {
        FixedArray<int, 4> const left{1, 2, 3, 4};
        FixedArray<int, 4> const right{5, 6, 7, 8};
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[compare-across-arrays-reported]: the child makes the pair that the sanitizer must report")
        bool const is_left_first = &left.at(index<0>()) < &right.at(index<0>());
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        ::foundation::core::report(::foundation::core::Sink::Err, "the compare across two arrays gave {}\n",
                                   is_left_first);
    });
    CRUCIBLE_TEST_ASSERT(test, has_ended_with_report(report));
}

// The same for two arrays of the heap: each array is one block of the
// allocator, and the two addresses are in two blocks.
void test_a_subtraction_across_two_heap_arrays_is_reported(TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report = run_in_child(test, [] noexcept {
        ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
        HeapArray<int> const left = mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<4>(), 1);
        HeapArray<int> const right = mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<4>(), 2);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[subtraction-across-heap-arrays]: the child makes the pair that the sanitizer must report")
        std::ptrdiff_t const gap =
            &*right.get(0).expect("the array holds an element") - &*left.get(0).expect("the array holds an element");
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        ::foundation::core::report(::foundation::core::Sink::Err, "the subtraction across two heap arrays gave {}\n",
                                   gap);
    });
    CRUCIBLE_TEST_ASSERT(test, has_ended_with_report(report));
}

// The two operations inside one array are defined, and the child ends with
// no report.
void test_a_pair_inside_one_array_is_accepted(TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report = run_in_child(test, [] noexcept {
        FixedArray<int, 4> const values{1, 2, 3, 4};
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[child-makes-pairs]: the child makes two pairs in one array that the sanitizer must accept")
        std::ptrdiff_t const gap = &values.at(index<3>()) - &values.at(index<0>());
        bool const is_first_below = &values.at(index<0>()) < &values.at(index<3>());
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        if (gap != 3 || !is_first_below) {
            ::foundation::core::fatal("the addresses of one array have their order and their distance");
        }
    });
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0) && !is_reported(report));
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_a_subtraction_across_two_arrays_is_reported(test);
    test_a_compare_across_two_arrays_is_reported(test);
    test_a_subtraction_across_two_heap_arrays_is_reported(test);
    test_a_pair_inside_one_array_is_accepted(test);
    return 0;
}
