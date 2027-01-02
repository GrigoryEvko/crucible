// The sleep of a thread on event files (foundation/os/EventFiles.h).
//
//   - A thread takes a table of descriptors of its own.  A file that the program opened before stays open for the
//     other threads, and the thread does not have it.
//   - The sleep ends at its time, and a watched file with no event ends no sleep.
//   - Another thread wakes the sleeper, also before the sleep starts.  Each wake ends one sleep.
//     A filter that refuses one of the two ways to the pipe stops no wake.
//   - A report of the thread still goes to the standard error of the process, also when that stream is a socket.  It
//     goes into none of the own files of the thread.
//   - A start closes no copy of a message queue of the program, so a request for a notice stands.
//   - A thread that did not start watches no file.  A path with no file and a file that tells no events give their
//     errors, and the ninth file has no place.
//   - A sleep can watch other files than the sleep before it.
//   - A sleep that the kernel refuses says so, so a caller does not take it for a time that is over.
//   - An event of the kernel ends the sleep with the place of its file, and no sleep after it.  A file that the kernel
//     removed leaves the watch.  The event is the freeze of an empty child group of the cgroup of the process.
// A build with ThreadSanitizer gives no table, and the test then holds only that refusal.

#include <foundation/os/EventFiles.h>

#include "../filtered_call.h"
#include "child_group.h"
#include "program_files.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Cgroup.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/os/FileReads.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/PathText.h>

#include <linux/close_range.h>
#include <linux/pidfd.h>
#include <sys/epoll.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace os = ::foundation::os;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_starter() noexcept { return ::fixy::BgLoadCtx{eff::testing::bg()}; }
constexpr eff::Test kTags = eff::testing::test();

// The words of the door are the ones of the kernel.
static_assert(os::kCloseRangeUnshare == CLOSE_RANGE_UNSHARE && os::kProcessIsOneThread == PIDFD_THREAD);
static_assert(os::kEventBytes == EPOLLIN && os::kEventChange == EPOLLPRI);
static_assert(os::kSetAdd == EPOLL_CTL_ADD && os::kSetRemove == EPOLL_CTL_DEL && os::kSetCloseOnExec == EPOLL_CLOEXEC);
static_assert(sizeof(os::KernelEventRecord) == sizeof(::epoll_event)
              && offsetof(os::KernelEventRecord, events) == offsetof(::epoll_event, events)
              && offsetof(os::KernelEventRecord, mark) == offsetof(::epoll_event, data));

constexpr std::uint64_t kMillisecond = 1000000;
// A sleep that only a wake can end inside of the time limit of a test.
constexpr std::uint64_t kHour = std::uint64_t{3600000} * kMillisecond;
// A file that the kernel takes into a set and that tells no change, and one that it does not take.
constexpr os::AbsoluteCText kFile{"/proc/meminfo"};
constexpr os::AbsoluteCText kFileWithNoEvents{"/proc/self/status"};

[[nodiscard]] std::size_t count_entries(os::AbsoluteCText folder) noexcept {
    std::size_t count = 0;
    bool const is_listed =
        os::for_each_entry(kTags.io, kTags.block, kTags.nondet, folder, [&count](os::DirectoryEntry const&) noexcept {
            ++count;
            return os::Visit::proceed;
        }).is_ok();
    CRUCIBLE_TEST_ASSERT(kTest, is_listed);
    return count;
}

struct Shared {
    ::fixy::Atomic<os::EventWaker> waker{};
    ::fixy::Atomic<std::uint64_t> woken_sleeps{0};
    ::fixy::Atomic<bool> has_started{false};
    ::fixy::Atomic<bool> is_refused{false};
};

template <::foundation::brand::IsBrand Brand>
struct SleeperThread {
    ::fixy::Ref<Shared, Brand> shared;

    void operator()() const noexcept {
        Shared& state = *shared;
        os::EventFiles files{};
        CRUCIBLE_TEST_ASSERT(kTest, files.watch(kTags.io, kTags.block, kFile).err().value_or(os::Errno::eio)
                                        == os::Errno::ebadf);
        if (files.start(kTags.io, kTags.block).is_err()) {
            state.is_refused.store_release(true);
            state.has_started.store_release(true);
            return;
        }
        // The two ends of the pipe, the set, and the listing itself.
        CRUCIBLE_TEST_ASSERT(kTest, count_entries("/proc/thread-self/fd") == 4);
        core::report(core::Sink::Err, "a thread with no standard error of its own reports\n");
        CRUCIBLE_TEST_ASSERT(kTest, count_entries("/proc/thread-self/fd") == 4);
        CRUCIBLE_TEST_ASSERT(kTest, files.watch(kTags.io, kTags.block, "/proc/no-such-file").is_err());
        CRUCIBLE_TEST_ASSERT(kTest, files.watch(kTags.io, kTags.block, kFileWithNoEvents).err().value_or(os::Errno::eio)
                                        == os::Errno::eperm);
        CRUCIBLE_TEST_ASSERT(kTest, count_entries("/proc/thread-self/fd") == 4);
        os::EventPlaces places{};
        for (std::size_t count = 0; count < os::kMostEventFiles; ++count)
            places.set(files.watch(kTags.io, kTags.block, kFile).expect("the kernel takes the file into the set"));
        CRUCIBLE_TEST_ASSERT(kTest, places.size() == os::kMostEventFiles);
        CRUCIBLE_TEST_ASSERT(kTest, files.watch(kTags.io, kTags.block, kFile).err().value_or(os::Errno::eio)
                                        == os::Errno::emfile);
        // Each sleep watches the files, no file, and the files again.
        for (os::EventPlaces const& watched : {places, os::EventPlaces{}, places}) {
            os::EventSleep const short_sleep = files.sleep(kTags.block, kMillisecond / 2, watched);
            CRUCIBLE_TEST_ASSERT(kTest, short_sleep.end == os::EventSleepEnd::time_over);
        }
        state.waker.store_release(files.waker());
        state.has_started.store_release(true);
        for (std::uint64_t sleep = 1; sleep <= 2; ++sleep) {
            os::EventSleep const slept = files.sleep(kTags.block, kHour, sleep == 1 ? places : os::EventPlaces{});
            CRUCIBLE_TEST_ASSERT(kTest, slept.end == os::EventSleepEnd::woken);
            state.woken_sleeps.store_release(sleep);
        }
    }
};

// Puts a filter on the calling thread that refuses the call, as the filter of a container does.  A host that refuses the
// filter gives none, and the thread then goes on with each call.
void refuse_call(crucible::test::FilteredSyscall call) noexcept {
    static_cast<void>(crucible::test::filter_call({.call = call, .mask = 0, .error = ::fixy::some(os::Errno::eperm)}));
}

// The waker has one way to the pipe when its filter refuses the other one (files of another table of
// foundation/os/ProcessPath.h).
template <::foundation::brand::IsBrand Brand>
struct WakerThread {
    ::fixy::Ref<Shared, Brand> shared;
    ::fixy::Option<crucible::test::FilteredSyscall> refused;

    void operator()() const noexcept {
        Shared& state = *shared;
        while (!state.has_started.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
        if (state.is_refused.load_acquire()) return;
        for (crucible::test::FilteredSyscall const call : refused)
            refuse_call(call);
        for (std::uint64_t sleep = 1; sleep <= 2; ++sleep) {
            os::EventWaker const waker = state.waker.load_acquire();
            CRUCIBLE_TEST_ASSERT(kTest, os::wake_event_sleeper(kTags.io, kTags.block, waker).is_ok());
            while (state.woken_sleeps.load_acquire() < sleep)
                CRUCIBLE_SPIN_PAUSE;
        }
    }
};

void test_another_thread_wakes_the_sleeper(::fixy::Option<crucible::test::FilteredSyscall> refused) {
    core::Immortal<Shared> held{};
    auto const shared = held.fill();
    std::size_t const before = count_entries("/proc/self/fd");
    auto read_beside_the_threads = [&shared, &refused, before](os::FileReads& reads) noexcept {
        SleeperThread sleeper{shared};
        WakerThread waker{shared, refused};
        ::fixy::thread::run_joined_raw_probe(grant_starter(), kTest, "two threads share a waker on purpose",
                                             ::fixy::thread::ThreadOptions{}, std::move(sleeper), std::move(waker))
            .expect("the host starts the two threads of the test");
        core::FixedText<16> text{};
        CRUCIBLE_TEST_ASSERT(kTest, reads.read_after(text).is_ok_and([](std::size_t count) { return count == 16; }));
        CRUCIBLE_TEST_ASSERT(kTest, count_entries("/proc/self/fd") == before + 1);
    };
    CRUCIBLE_TEST_ASSERT(kTest, os::with_file_reads(kTags.io, kTags.block, kFile, read_beside_the_threads).is_ok());
    Shared const& state = *shared;
    ::fixy::check::pass(kTest, "a thread with a table of its own slept {} times to a wake\n",
                        state.woken_sleeps.load_acquire());
}

using GroupPath = os::AbsolutePathText<::fixy::kPathBytes>;

struct WatchedGroup {
    GroupPath folder{"/sys/fs/cgroup"};
    GroupPath events{"/sys/fs/cgroup"};
    GroupPath freeze{"/sys/fs/cgroup"};
    ::fixy::Atomic<bool> is_watched{false};
};

[[nodiscard]] ::fixy::TextView text_of(os::AbsoluteCText path) noexcept { return path.c_text().view(); }

// Names a file of the child group of a group.  No other process names that child.
[[nodiscard]] bool name_file(GroupPath& path, core::TextView parent, core::CText file) noexcept {
    std::uint64_t const process = std::to_underlying(::fixy::process::current_process(kTest));
    return (parent == core::TextView{"/"} || path.append(parent).is_ok())
        && path.append(core::CText{"/event-files-of-"}).is_ok() && path.append_decimal(process).is_ok()
        && path.append(file).is_ok();
}

[[nodiscard]] bool name_child(WatchedGroup& group, core::TextView parent) noexcept {
    return name_file(group.folder, parent, core::CText{""})
        && name_file(group.events, parent, core::CText{"/cgroup.events"})
        && name_file(group.freeze, parent, core::CText{"/cgroup.freeze"});
}

// The thread watches the events of the group.  It sleeps through a time with no event, up to an event that comes in a
// sleep, and through a time after it.  Then the group ends, and the file leaves the watch.
template <::foundation::brand::IsBrand Brand>
struct GroupSleeper {
    ::fixy::Ref<WatchedGroup, Brand> group;

    void operator()() const noexcept {
        WatchedGroup& state = *group;
        os::EventFiles files{};
        if (files.start(kTags.io, kTags.block).is_err()) {
            state.is_watched.store_release(true);
            return;
        }
        os::EventPlaces places{};
        os::EventPlace const place =
            files.watch(kTags.io, kTags.block, state.events.c_text()).expect("the kernel tells the events of a group");
        places.set(place);
        auto const sleep_of = [&files, &places](std::uint64_t nanoseconds) noexcept {
            return files.sleep(kTags.block, nanoseconds, places);
        };
        CRUCIBLE_TEST_ASSERT(kTest, sleep_of(kMillisecond).end == os::EventSleepEnd::time_over);
        state.is_watched.store_release(true);
        os::EventSleep const told = sleep_of(kHour);
        CRUCIBLE_TEST_ASSERT(kTest, told.end == os::EventSleepEnd::event && told.place == place);
        CRUCIBLE_TEST_ASSERT(kTest, sleep_of(kMillisecond).end == os::EventSleepEnd::time_over);
        std::size_t const open_files = count_entries("/proc/thread-self/fd");
        // The kernel tells at most one change of the file in ten milliseconds, and it tells no removal to a set that holds
        // the file.  So the file leaves the set for one sleep, and the next sleep finds that it is gone.
        CRUCIBLE_TEST_ASSERT(kTest, files.sleep(kTags.block, kMillisecond, os::EventPlaces{}).end
                                        == os::EventSleepEnd::time_over);
        CRUCIBLE_TEST_ASSERT(kTest, test_child_group::remove_group(text_of(state.folder.c_text())));
        CRUCIBLE_TEST_ASSERT(kTest, sleep_of(kHour).end == os::EventSleepEnd::woken);
        CRUCIBLE_TEST_ASSERT(kTest, count_entries("/proc/thread-self/fd") == open_files - 1);
        CRUCIBLE_TEST_ASSERT(kTest, sleep_of(kMillisecond).end == os::EventSleepEnd::time_over);
    }
};

template <::foundation::brand::IsBrand Brand>
struct GroupFreezer {
    ::fixy::Ref<WatchedGroup, Brand> group;

    void operator()() const noexcept {
        while (!(*group).is_watched.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
        CRUCIBLE_TEST_ASSERT(kTest, test_child_group::freeze_group(text_of((*group).freeze.c_text())));
    }
};

// False when the host refuses the test a child of the group.
[[nodiscard]] bool is_event_told_below(core::TextView parent) {
    core::Immortal<WatchedGroup> held{};
    auto const group = held.fill();
    if (!name_child(*group, parent) || !test_child_group::make_group(text_of((*group).folder.c_text()))) return false;
    GroupSleeper sleeper{group};
    GroupFreezer freezer{group};
    ::fixy::thread::run_joined_raw_probe(grant_starter(), kTest, "two threads share the paths of a group on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(sleeper), std::move(freezer))
        .expect("the host starts the two threads of the test");
    // The sleeper removed the group, unless the build gives no table of descriptors.
    static_cast<void>(test_child_group::remove_group(text_of((*group).folder.c_text())));
    return true;
}

// The group of a login session belongs to root, and the one of the service manager of the user belongs to the user.  So
// the test takes the second one when the group of the process refuses a child.
void test_an_event_of_the_kernel_ends_the_sleep() {
    core::FixedText<::fixy::kPathBytes> membership{};
    CRUCIBLE_TEST_ASSERT(kTest, os::read_file(kTags.io, kTags.block, "/proc/self/cgroup", membership).is_ok());
    bool has_event = ::fixy::cgroup::cgroup_path_of(membership.view()).is_some_and(is_event_told_below);
    std::uint64_t const user = std::to_underlying(::fixy::process::current_user(kTest));
    os::AbsolutePathText<128> manager{"/user.slice/user-"};
    CRUCIBLE_TEST_ASSERT(
        kTest, manager.append_decimal(user).is_ok() && manager.append(core::CText{".slice/user@"}).is_ok()
                   && manager.append_decimal(user).is_ok() && manager.append(core::CText{".service"}).is_ok());
    has_event = has_event || is_event_told_below(text_of(manager.c_text()));
    ::fixy::check::pass(kTest, "{}\n",
                        has_event ? core::TextView{"an event of the kernel ended a sleep"}
                                  : core::TextView{"the host gives the test no group, so no event came"});
}

// The filter stays on the thread, so the thread is one of its own.
struct RefusedSleeper {
    void operator()() const noexcept {
        os::EventFiles files{};
        if (files.start(kTags.io, kTags.block).is_err()) return;
        CRUCIBLE_TEST_ASSERT(kTest, files.sleep(kTags.block, kMillisecond, os::EventPlaces{}).end
                                        == os::EventSleepEnd::time_over);
        if (!crucible::test::filter_call({.call = crucible::test::FilteredSyscall::epoll_pwait,
                                          .mask = 0,
                                          .error = ::fixy::some(os::Errno::eperm)}))
            return;
        CRUCIBLE_TEST_ASSERT(kTest,
                             files.sleep(kTags.block, kHour, os::EventPlaces{}).end == os::EventSleepEnd::refused);
    }
};

void test_a_refused_sleep_tells_no_time() {
    ::fixy::thread::run_joined_raw_probe(grant_starter(), kTest, "one thread shares nothing",
                                         ::fixy::thread::ThreadOptions{}, RefusedSleeper{})
        .expect("the host starts the thread of the test");
}

// A thread that takes a table of its own closes no file of the program, also not a copy: the close of a copy can end
// something that the program asked the kernel for.
struct StartingThread {
    void operator()() const noexcept {
        os::EventFiles files{};
        static_cast<void>(files.start(kTags.io, kTags.block).is_ok());
    }
};

void test_a_start_leaves_the_requests_of_the_program() {
    auto const opened = test_program_files::open_queue_with_notice();
    for (test_program_files::QueueNumber const queue : opened) {
        CRUCIBLE_TEST_ASSERT(kTest, test_program_files::has_notice(queue));
        ::fixy::thread::run_joined_raw_probe(grant_starter(), kTest, "one thread shares nothing",
                                             ::fixy::thread::ThreadOptions{}, StartingThread{})
            .expect("the host starts the thread of the test");
        CRUCIBLE_TEST_ASSERT(kTest, test_program_files::has_notice(queue));
        test_program_files::close_queue(queue);
    }
    ::fixy::check::pass(kTest, "{}\n",
                        opened.is_some() ? core::TextView{"the request of the program stands after a start"}
                                         : core::TextView{"the host gives the test no message queue"});
}

// The numbers 1 and 2 of the thread hold no file that takes a write, with each count of watched files and after a file
// left the watch.  So a report of the thread never goes into one of its own files.
struct NumberedThread {
    void operator()() const noexcept {
        os::EventFiles files{};
        if (files.start(kTags.io, kTags.block).is_err()) return;
        CRUCIBLE_TEST_ASSERT(kTest, !test_program_files::takes_a_write(1) && !test_program_files::takes_a_write(2));
        os::EventPlaces places{};
        for (std::size_t count = 0; count < os::kMostEventFiles; ++count) {
            places.set(files.watch(kTags.io, kTags.block, kFile).expect("the kernel takes the file into the set"));
            CRUCIBLE_TEST_ASSERT(kTest,
                                 files.sleep(kTags.block, kMillisecond, places).end == os::EventSleepEnd::time_over);
            core::report(core::Sink::Err, "a thread with {} watched files reports\n", count + 1);
            CRUCIBLE_TEST_ASSERT(kTest, !test_program_files::takes_a_write(1) && !test_program_files::takes_a_write(2));
        }
        // A wake of the thread by itself opens the write end one more time, and it closes that number again.
        CRUCIBLE_TEST_ASSERT(kTest, os::wake_event_sleeper(kTags.io, kTags.block, files.waker()).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, files.sleep(kTags.block, kHour, places).end == os::EventSleepEnd::woken);
        CRUCIBLE_TEST_ASSERT(kTest, !test_program_files::takes_a_write(1) && !test_program_files::takes_a_write(2));
    }
};

void test_no_file_of_the_thread_takes_a_report() {
    ::fixy::thread::run_joined_raw_probe(grant_starter(), kTest, "one thread shares nothing",
                                         ::fixy::thread::ThreadOptions{}, NumberedThread{})
        .expect("the host starts the thread of the test");
}

constexpr core::TextView kReport{"the thread with no standard error reports\n"};

// The thread reports to the standard error of the process, also when its filter refuses one way to that stream.
struct ReportingThread {
    ::fixy::Option<crucible::test::FilteredSyscall> refused;

    void operator()() const noexcept {
        os::EventFiles files{};
        static_cast<void>(files.start(kTags.io, kTags.block).is_ok());
        for (crucible::test::FilteredSyscall const call : refused)
            refuse_call(call);
        core::report(core::Sink::Err, "{}", kReport);
    }
};

// A socket takes no open of its path, so the thread needs the copy of the descriptor there.  A pipe takes both ways.
void test_a_report_finds_the_stream_of_the_process(test_program_files::StreamKind kind,
                                                   ::fixy::Option<crucible::test::FilteredSyscall> refused) {
    auto const text = test_program_files::read_reports_of(kind, [&refused]() noexcept {
        ::fixy::thread::run_joined_raw_probe(grant_starter(), kTest, "one thread shares nothing",
                                             ::fixy::thread::ThreadOptions{}, ReportingThread{refused})
            .expect("the host starts the thread of the test");
    });
    CRUCIBLE_TEST_ASSERT(kTest, text.is_some_and([](auto const& found) noexcept { return found.view() == kReport; }));
}

void test_a_waker_of_no_thread_wakes_nobody() {
    core::Result<core::Unit, os::Errno> const woken = os::wake_event_sleeper(kTags.io, kTags.block, os::EventWaker{});
    CRUCIBLE_TEST_ASSERT(kTest, woken.err().value_or(os::Errno::eio) == os::Errno::esrch);
}

}  // namespace

int main() {
    using crucible::test::FilteredSyscall;
    using test_program_files::StreamKind;
    // A kernel before 6.9 gives no descriptor of one thread, so the open of the path is the one way there.
    bool const has_two_ways = os::running_kernel() >= os::KernelVersion{6, 9, 0};
    test_another_thread_wakes_the_sleeper(::fixy::none);
    test_another_thread_wakes_the_sleeper(::fixy::some(FilteredSyscall::pidfd_getfd));
    if (has_two_ways) test_another_thread_wakes_the_sleeper(::fixy::some(FilteredSyscall::openat));
    test_a_report_finds_the_stream_of_the_process(StreamKind::socket, ::fixy::none);
    test_a_report_finds_the_stream_of_the_process(StreamKind::pipe, ::fixy::some(FilteredSyscall::pidfd_getfd));
    test_a_report_finds_the_stream_of_the_process(StreamKind::pipe, ::fixy::some(FilteredSyscall::openat));
    ::fixy::check::pass(kTest, "a report finds a socket and a pipe of the process\n");
    test_an_event_of_the_kernel_ends_the_sleep();
    test_a_refused_sleep_tells_no_time();
    test_a_waker_of_no_thread_wakes_nobody();
    test_no_file_of_the_thread_takes_a_report();
    test_a_start_leaves_the_requests_of_the_program();
    return 0;
}
