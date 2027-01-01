#pragma once

// The threads of a test process, for a test that shows that a call leaves no thread behind.
//
// A join returns when the kernel clears the id of the thread.  The kernel takes the entry of the thread out of
// /proc/self/task after that, and up to some hundred microseconds later on a busy host.  So a count of the threads right
// after a join can be too high, and a test that keeps such a count waits for a thread that never comes back.  The class
// here keeps the id of each thread.  A thread that ends later then changes nothing, and a thread that the code under
// test leaves behind has an id that the class does not know.  The mappings and the descriptors have no such delay: a
// thread gives them back with its own calls, which end before the join.
//
//   ThreadsAtRest const at_rest{};    before the code under test starts a thread
//   at_rest.is_reached()              true when no other thread is in the process
//   at_rest.wait_until_reached();     after the calls that must leave no thread behind

#include "bounded_wait.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/MemoryHelper.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Parse.h>
#include <foundation/core/TextJoin.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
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

// Calls visit with the entry of each thread of the process.  An error ends the test.  Complexity: O(n) in the threads.
template <class Visit>
void visit_threads(Visit const& visit) noexcept {
    constexpr ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    auto take_entry = [&visit](::foundation::os::DirectoryEntry const& entry) noexcept {
        visit(entry);
        return ::foundation::os::Visit::proceed;
    };
    ::foundation::os::for_each_entry(test.cap().io, test.cap().block, test.cap().nondet, "/proc/self/task", take_entry)
        .expect("the test lists the threads of its process");
}

[[nodiscard]] inline ::fixy::process::ThreadId thread_of(::foundation::os::DirectoryEntry const& entry) noexcept {
    return ::fixy::process::ThreadId{
        ::foundation::core::parse<std::uint32_t>(entry.name().view()).expect("an entry of a thread is its id")};
}

// The threads that live as long as the process: the first thread, and the thread that the runtime of a sanitizer starts
// at the first start of another thread.  So the constructor ends one thread first, and then it takes the ids.  A joined
// thread of earlier code can still be among them.  A later thread with the same id would count as one at rest, but the
// kernel gives the ids in a circle up to pid_max, so an id comes back only after all the others.  The memory helper of
// the process comes and goes with the takes of the test, so such a test runs with no helper.
class ThreadsAtRest final {
public:
    ThreadsAtRest() noexcept {
        ::fixy::pages::set_memory_helper(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                         ::fixy::pages::MemoryHelper::off);
        static_cast<void>(end_one_thread());
        visit_threads([this](::foundation::os::DirectoryEntry const& entry) noexcept {
            static_cast<void>(threads_.append(thread_of(entry)).expect("a test at rest has few threads"));
        });
    }

    // Complexity: O(n * m) in the threads of the process and the threads at rest.
    [[nodiscard]] bool is_reached() const noexcept {
        bool has_other = false;
        visit_threads([this, &has_other](::foundation::os::DirectoryEntry const& entry) noexcept {
            if (!is_at_rest_(thread_of(entry))) has_other = true;
        });
        return !has_other;
    }

    // Waits until the process has no other thread.  A thread that stays ends the test with its name and its wait.
    void wait_until_reached() const noexcept {
        bounded_wait::wait_for(
            "the threads of the code under test end", [this]() noexcept { return is_reached(); },
            [this]() noexcept { report_others_(); });
    }

private:
    [[nodiscard]] bool is_at_rest_(::fixy::process::ThreadId asked) const noexcept {
        for (::fixy::process::ThreadId const thread : threads_)
            if (thread == asked) return true;
        return false;
    }

    // The name of each other thread and the function of the kernel in which it sleeps.
    void report_others_() const noexcept {
        visit_threads([this](::foundation::os::DirectoryEntry const& entry) noexcept {
            if (is_at_rest_(thread_of(entry))) return;
            ::foundation::core::FixedText<64> name{};
            ::foundation::core::FixedText<64> sleep{};
            read_file_of_(entry, ::foundation::core::TextLiteral{"/comm"}, name);
            read_file_of_(entry, ::foundation::core::TextLiteral{"/wchan"}, sleep);
            ::fixy::report(::fixy::Sink::Err, "the thread {} stays, its wait is {} and its name is {}\n",
                           entry.name().view(), sleep.view(), name.view());
        });
    }

    // A thread that ended in the meantime leaves the text empty.
    static void read_file_of_(::foundation::os::DirectoryEntry const& entry, auto file,
                              ::foundation::core::FixedText<64>& text) noexcept {
        constexpr ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
        auto const path = ::foundation::os::join_absolute_path<320>(::foundation::core::TextLiteral{"proc/self/task/"},
                                                                    entry.name(), file);
        static_cast<void>(::foundation::os::read_file(test.cap().io, test.cap().block, path.c_text(), text));
    }

    ::fixy::FixedList<::fixy::process::ThreadId, 64> threads_{};
};

}  // namespace crucible::test
