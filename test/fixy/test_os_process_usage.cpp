// The page faults of the process (fixy/os/ProcessUsage.h).
//
//   1. The touch of a fresh page counts one minor fault, also in a thread that ended.
//   2. The touch of a page that another thread gives counts one major fault.
//   3. A filter that refuses the call gives its error, and no count.
//
// Another thread of the test program can fault too, so each count has a lower bound only.

#include <fixy/os/ProcessUsage.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/OwnedThread.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include "../counted_faults.h"
#include "../filtered_call.h"
#include "copy_fork.h"

#include <cstddef>
#include <cstdint>

namespace {

using crucible::test::HandledPages;
using ::fixy::process::PageFaults;

constexpr std::size_t kPages = 64;
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_background() noexcept {
    return ::fixy::BgLoadCtx{::foundation::effects::testing::bg()};
}

[[nodiscard]] PageFaults read_faults() noexcept {
    return ::fixy::process::read_page_faults(kTest).expect("the kernel gives the counts");
}

// Runs body in a thread, and waits for its end.
template <class Body>
void run_in_a_thread(Body body) noexcept {
    ::fixy::thread::OwnedThread const thread =
        ::fixy::thread::mint_owned_thread(grant_background(), ::fixy::thread::ThreadOptions{}, body)
            .expect("the thread starts");
}

void test_fresh_pages_are_minor_faults() noexcept {
    PageFaults const before = read_faults();
    CRUCIBLE_TEST_ASSERT(kTest, crucible::test::touch_fresh_pages(kPages));
    PageFaults const between = read_faults();
    CRUCIBLE_TEST_ASSERT(kTest, between.minor - before.minor >= kPages);
    run_in_a_thread([]() noexcept { CRUCIBLE_TEST_ASSERT(kTest, crucible::test::touch_fresh_pages(kPages)); });
    CRUCIBLE_TEST_ASSERT(kTest, read_faults().minor - between.minor >= kPages);
    ::fixy::check::pass(kTest, "  test_fresh_pages_are_minor_faults: PASSED\n");
}

void test_pages_of_a_thread_are_major_faults() noexcept {
    HandledPages const pages = HandledPages::make(kPages);
    if (!pages.is_ready()) {
        pages.close();
        ::fixy::check::pass(kTest, "  test_pages_of_a_thread_are_major_faults: the kernel gives no userfaultfd\n");
        return;
    }
    PageFaults const before = read_faults();
    auto const give_each = [descriptor = pages.descriptor()]() noexcept {
        for (std::size_t given = 0; given < kPages; ++given)
            CRUCIBLE_TEST_ASSERT(kTest, HandledPages::give_a_page(descriptor));
    };
    {
        ::fixy::thread::OwnedThread const giver =
            ::fixy::thread::mint_owned_thread(grant_background(), ::fixy::thread::ThreadOptions{}, give_each)
                .expect("the thread starts");
        pages.touch_each();
    }
    CRUCIBLE_TEST_ASSERT(kTest, read_faults().major - before.major >= kPages);
    pages.close();
    ::fixy::check::pass(kTest, "  test_pages_of_a_thread_are_major_faults: PASSED\n");
}

// The first argument of the read is zero, the word of the process.
void test_a_refused_read_gives_its_error() noexcept {
    using crucible::test::CopyFork;
    CopyFork const forked = CopyFork::here();
    if (forked.is_child()) {
        bool const is_filtered = crucible::test::filter_call(crucible::test::FilteredCall{
            .call = crucible::test::FilteredSyscall::getrusage, .error = ::fixy::some(::foundation::os::Errno::eperm)});
        // A host that refuses the filter has nothing to test here.
        if (is_filtered) {
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::process::read_page_faults(kTest).err()
                                            == ::fixy::some(::foundation::os::Errno::eperm));
        }
        return CopyFork::end_child<void>();
    }
    CRUCIBLE_TEST_ASSERT(kTest, forked.has_child_ended_well());
    ::fixy::check::pass(kTest, "  test_a_refused_read_gives_its_error: PASSED\n");
}

}  // namespace

int main() {
    test_fresh_pages_are_minor_faults();
    test_pages_of_a_thread_are_major_faults();
    test_a_refused_read_gives_its_error();
    ::fixy::check::pass(kTest, "test_os_process_usage: all PASSED\n");
    return 0;
}
