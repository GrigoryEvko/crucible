#pragma once

// The threads of a test process, for a test that shows that a call leaves no thread behind.
//
// A join returns when the kernel clears the id of the thread.  The kernel takes the entry of the thread out of
// /proc/self/task after that, and much later on a busy host.  So a count right after a join can be too high, and a test
// that keeps such a count waits for a thread that never comes back.  The mappings and the descriptors have no such delay:
// a thread gives them back with its own calls, which end before the join.
//
//   ThreadsAtRest const at_rest{};    as the first statement of main, before the code under test starts a thread
//   at_rest.wait_until_reached();     after the calls that must leave no thread behind

#include "bounded_wait.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/MemoryHelper.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PathText.h>

#include <cstdint>
#include <utility>

namespace crucible::test {

// The entries of a directory of /proc/self, or the error of its open or of its read.  Complexity: O(n) in the entries.
[[nodiscard]] inline ::fixy::Result<std::uint64_t, ::foundation::os::Errno>
try_count_entries(::foundation::os::AbsoluteCText path) noexcept {
    constexpr ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    std::uint64_t entries = 0;
    auto count = [&entries](::foundation::os::DirectoryEntry const& /*entry*/) noexcept {
        ++entries;
        return ::foundation::os::Visit::proceed;
    };
    CRUCIBLE_TRY(_, ::foundation::os::for_each_entry(test.cap().io, test.cap().block, test.cap().nondet, path, count)
                        .map_err([](::foundation::os::ListingError fault) noexcept { return fault.error; }));
    return entries;
}

// The same count.  An error ends the test.
[[nodiscard]] inline std::uint64_t count_entries(::foundation::os::AbsoluteCText path) noexcept {
    return try_count_entries(path).expect("the test lists a directory of its process");
}

// The id of a thread that ended, and whose entry the kernel took out of /proc/self/task.
[[nodiscard]] inline ::fixy::process::ThreadId end_one_thread() noexcept {
    static constexpr ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::Atomic<::fixy::process::ThreadId> cell{::fixy::process::ThreadId{0}};
    bool const is_run = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [&cell]() noexcept {
                            cell.store_release(::fixy::process::current_thread(test));
                        }).is_ok();
    CRUCIBLE_TEST_ASSERT(test, is_run);
    ::fixy::process::ThreadId const ended = cell.load_acquire();

    ::foundation::os::AbsolutePathText<64> path{"/proc/self/task/"};
    path.append_decimal(std::to_underlying(ended)).expect("the path of a thread fits its text");
    bounded_wait::wait_for("the kernel takes the entry of a joined thread out of /proc/self/task", [&path]() noexcept {
        return try_count_entries(path.c_text()).err() == ::fixy::some(::foundation::os::Errno::enoent);
    });
    return ended;
}

// The threads that live as long as the process: the first thread, and the thread that the runtime of a sanitizer starts
// at the first start of another thread.  So the constructor ends one thread first, and then it counts.  No other thread
// can be there, when the code under test has started none.  The memory helper of the process comes and goes with the
// takes of the test, so such a test runs with no helper.
class ThreadsAtRest final {
public:
    ThreadsAtRest() noexcept {
        ::fixy::pages::set_memory_helper(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                         ::fixy::pages::MemoryHelper::off);
        static_cast<void>(end_one_thread());
        count_ = count_entries("/proc/self/task");
    }

    // Waits until the process has these threads and no other one.  A thread that stays ends the test.
    void wait_until_reached() const noexcept {
        bounded_wait::wait_for("the threads of the code under test end",
                               [this]() noexcept { return count_entries("/proc/self/task") == count_; });
    }

private:
    std::uint64_t count_ = 0;
};

}  // namespace crucible::test
