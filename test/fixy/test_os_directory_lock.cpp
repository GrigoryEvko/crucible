// The lock of a directory (fixy/os/DirectoryLock.h).
//
// A directory has one owner of its lock among the opens of all processes, and
// each refusal comes at once.  The end of the owner gives the lock back.  A child
// after a fork does not own the lock, and its fork closes the number of it: the end
// of its copy leaves the lock to the parent and closes no later number of the child,
// and a child that lives on after a kill of the owner does not keep the lock.  A
// directory of a file system that is not local gives a lock only to a caller that
// states one machine and one mount.  A call of the mint that fails refuses the lock
// with its errno.
//
// Each wait of a process for another one ends when the other one makes an entry
// in the directory of the test, or when that process is gone.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/DirectoryLock.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PathText.h>

#include <cstdint>
#include <utility>

namespace {

namespace fs = ::fixy::fs;
namespace fp = ::fixy::process;
using ::foundation::os::Errno;

// The context of each door of the test.
constexpr ::fixy::TestRunnerCtx kCtx{::foundation::effects::testing::test()};

using LockResult = ::fixy::Result<fs::DirectoryLock, fs::DirectoryLockFault>;

[[nodiscard]] fs::TemporaryDirectory make_owner() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    return std::move(fs::mint_temporary_directory(kCtx, roots.ref()).expect("the temporary directory opens")).consume();
}

[[nodiscard]] LockResult lock_of(fs::TemporaryDirectory const& dir) {
    return fs::mint_directory_lock(kCtx, dir.ref(), fs::LockReach::local_file_system);
}

// True when the mint gave the refusal with the error.
[[nodiscard]] bool is_refused_with(LockResult const& minted, fs::LockRefusal refusal, Errno error) {
    return minted.is_err_and([refusal, error](fs::DirectoryLockFault const& fault) noexcept {
        return fault.refusal == refusal && fault.error == error;
    });
}

// True when another owner holds the lock of dir.
[[nodiscard]] bool is_in_use(fs::TemporaryDirectory const& dir) {
    return is_refused_with(lock_of(dir), fs::LockRefusal::in_use, Errno::eagain);
}

// Runs body in a child, and ends the test when the child does not exit with 0.
template <class Body>
void run_in_child(Body const& body) {
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(kCtx, body).expect("the test starts a child")).expect("the test waits for its child");
    if (!report.is_exit_with(0)) {
        ::fixy::report(::fixy::Sink::Err, "the child wrote: {}\n", report.output());
        ::fixy::fatal("a child of the test found a failure");
    }
}

// Tells the other processes of the test that this one got to name.
void make_sign(fs::TemporaryDirectory const& dir, ::fixy::CText name) {
    CRUCIBLE_TEST_ASSERT(kCtx, fs::make_directory_at(kCtx, dir.ref(), name).is_ok());
}

// Sleeps for one millisecond, between two looks at another process.
void rest() {
    constexpr std::uint64_t kMillisecond = 1000000;
    static_cast<void>(::fixy::time::mint_bounded_sleep<kMillisecond>(kCtx).sleep_for(kMillisecond));
}

// The largest count of looks at a sign.  A process of a failed test ends after them.
constexpr std::uint32_t kLooks = 20000;

// Waits until a process makes the sign name.  The end of the process of writer ends
// the wait too.
void wait_for_sign(fs::TemporaryDirectory const& dir, ::fixy::CText name, fp::ProcessId writer) {
    for (std::uint32_t look = 0; look < kLooks; ++look) {
        if (fs::has_entry_at(kCtx, dir.ref(), name).value_or(false)) return;
        if (fp::probe_process(kCtx, writer) == fp::ProcessState::gone) return;
        rest();
    }
}

// A second mint gives in_use at once: in the process of the owner, in a child
// that shares the lock, and in a process that opens the directory itself.  The
// end of the owner frees the lock.
void check_one_owner() {
    fs::TemporaryDirectory const dir = make_owner();
    {
        fs::DirectoryLock const owner = lock_of(dir).expect("the directory has no owner");
        CRUCIBLE_TEST_ASSERT(kCtx, owner.is_of_this_process() && is_in_use(dir));
        run_in_child([&dir] { CRUCIBLE_TEST_ASSERT(kCtx, is_in_use(dir)); });
        CRUCIBLE_TEST_ASSERT(kCtx, is_in_use(dir));
    }
    run_in_child([&dir] { CRUCIBLE_TEST_ASSERT(kCtx, lock_of(dir).is_ok()); });
    CRUCIBLE_TEST_ASSERT(kCtx, lock_of(dir).is_ok());
}

// A move takes the lock, and the end of the empty source frees nothing.
void check_a_move_takes_the_lock() {
    fs::TemporaryDirectory const dir = make_owner();
    ::fixy::Option<fs::DirectoryLock> taken{};
    {
        fs::DirectoryLock source = lock_of(dir).expect("the directory has no owner");
        taken = ::fixy::some(std::move(source));
    }
    CRUCIBLE_TEST_ASSERT(
        kCtx, taken.is_some_and([](fs::DirectoryLock const& lock) noexcept { return lock.is_of_this_process(); }));
    CRUCIBLE_TEST_ASSERT(kCtx, is_in_use(dir));
    taken = ::fixy::none;
    CRUCIBLE_TEST_ASSERT(kCtx, lock_of(dir).is_ok());
}

// A child shares the lock and does not own it.  The end of its copy leaves the
// lock to the parent: an unlock there would free the lock of the parent, and a
// second owner would get it with no error.
void check_a_child_does_not_own_the_lock() {
    fs::TemporaryDirectory const dir = make_owner();
    fs::DirectoryLock owner = lock_of(dir).expect("the directory has no owner");
    run_in_child([&owner] { CRUCIBLE_TEST_ASSERT(kCtx, !owner.is_of_this_process()); });
    CRUCIBLE_TEST_ASSERT(kCtx, owner.is_of_this_process());
    run_in_child([&owner, &dir] {
        // The fork closed the number of the lock, so this open can get it.
        fs::DirectoryHandle const later =
            fs::open_directory_at(kCtx, dir.ref(), ".").expect("the child opens the directory");
        { fs::DirectoryLock const ended = std::move(owner); }
        CRUCIBLE_TEST_ASSERT(kCtx, fs::has_entry_at(kCtx, later.ref(), "absent").is_ok()
                                       && "the end of the copy closes no number of the child");
    });
    CRUCIBLE_TEST_ASSERT(kCtx, is_in_use(dir) && "the end of the copy of a child leaves the lock to its parent");
}

// The end of the owner frees the lock while a child of it lives.
void check_the_end_of_an_owner_with_a_child() {
    fs::TemporaryDirectory const dir = make_owner();
    fp::ProcessId const test = fp::current_process(kCtx);
    ::fixy::Option<fp::Child> child{};
    {
        fs::DirectoryLock const owner = lock_of(dir).expect("the directory has no owner");
        child = ::fixy::some(
            fp::spawn_child(kCtx, [&dir, test] { wait_for_sign(dir, "end", test); }).expect("the test starts a child"));
        CRUCIBLE_TEST_ASSERT(kCtx, is_in_use(dir));
    }
    CRUCIBLE_TEST_ASSERT(kCtx, lock_of(dir).is_ok() && "a living child does not keep the lock of an ended owner");
    make_sign(dir, "end");
}

// A kill of the owner frees the lock when no child lives.
void check_a_killed_owner() {
    fs::TemporaryDirectory const dir = make_owner();
    fp::ProcessId const test = fp::current_process(kCtx);
    fp::Child owner = fp::spawn_child(kCtx, [&dir, test] {
                          fs::DirectoryLock const lock = lock_of(dir).expect("the directory has no owner");
                          make_sign(dir, "owned");
                          wait_for_sign(dir, "never", test);
                      }).expect("the test starts a child");
    wait_for_sign(dir, "owned", test);
    CRUCIBLE_TEST_ASSERT(kCtx, is_in_use(dir));
    fp::ChildReport const report =
        fp::wait_within(std::move(owner), fp::WaitLimit{1}).expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kCtx, report.is_ended_at_limit() && report.is_signaled_by(fp::kLimitSignal));
    CRUCIBLE_TEST_ASSERT(kCtx, lock_of(dir).is_ok() && "a kill of the owner leaves no lock");
}

// A kill of the owner frees the lock also when a child of it lives on, as a loader
// of data does.  So a run that starts again gets the directory at once.
void check_a_killed_owner_with_a_child() {
    fs::TemporaryDirectory const dir = make_owner();
    fp::ProcessId const test = fp::current_process(kCtx);
    fp::Child owner = fp::spawn_child(kCtx, [&dir, test] {
                          fs::DirectoryLock const lock = lock_of(dir).expect("the directory has no owner");
                          fp::Child const heir = fp::spawn_child(kCtx, [&dir, test] {
                                                     make_sign(dir, "heir");
                                                     wait_for_sign(dir, "end", test);
                                                     make_sign(dir, "left");
                                                 }).expect("the owner starts a child");
                          wait_for_sign(dir, "never", test);
                      }).expect("the test starts a child");
    wait_for_sign(dir, "heir", test);
    fp::ChildReport const report =
        fp::wait_within(std::move(owner), fp::WaitLimit{1}).expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kCtx, report.is_signaled_by(fp::kLimitSignal));
    CRUCIBLE_TEST_ASSERT(kCtx, lock_of(dir).is_ok() && "a living child does not keep the lock of its killed parent");
    make_sign(dir, "end");
    // The child looks at the directory, so it leaves before the directory goes.
    wait_for_sign(dir, "left", test);
}

// Three locks of one process beside a fork.  The owner ends the first one, so a free
// cell of the table stands before the two others.  A child that lives on after a kill
// of the owner keeps none of the two.  A child of that child closes no number that the
// child opened after its fork, such as the numbers of the two locks.
void check_more_locks_beside_a_fork() {
    fs::TemporaryDirectory const first = make_owner();
    fs::TemporaryDirectory const second = make_owner();
    fs::TemporaryDirectory const third = make_owner();
    fp::ProcessId const test = fp::current_process(kCtx);
    auto const live_on = [&first, &second, &third, test] {
        fs::DirectoryHandle const later = fs::open_directory_at(kCtx, second.ref(), ".").expect("the child opens it");
        fs::DirectoryHandle const latest = fs::open_directory_at(kCtx, third.ref(), ".").expect("the child opens it");
        run_in_child([&later, &latest] {
            CRUCIBLE_TEST_ASSERT(kCtx, fs::has_entry_at(kCtx, later.ref(), "absent").is_ok()
                                           && fs::has_entry_at(kCtx, latest.ref(), "absent").is_ok()
                                           && "a child of a child closes no number of a lock that is gone");
        });
        make_sign(first, "heir");
        wait_for_sign(first, "end", test);
        make_sign(first, "left");
    };
    fp::Child owner = fp::spawn_child(kCtx, [&first, &second, &third, &live_on, test] {
                          ::fixy::Option<fs::DirectoryLock> ended =
                              ::fixy::some(lock_of(first).expect("the first directory has no owner"));
                          fs::DirectoryLock const kept = lock_of(second).expect("the second directory has no owner");
                          fs::DirectoryLock const last = lock_of(third).expect("the third directory has no owner");
                          ended = ::fixy::none;
                          fp::Child const heir = fp::spawn_child(kCtx, live_on).expect("the owner starts a child");
                          wait_for_sign(first, "never", test);
                      }).expect("the test starts a child");
    wait_for_sign(first, "heir", test);
    CRUCIBLE_TEST_ASSERT(kCtx, fs::has_entry_at(kCtx, first.ref(), "heir").value_or(false)
                                   && "the living child got to its sign");
    CRUCIBLE_TEST_ASSERT(kCtx, is_in_use(second) && is_in_use(third) && lock_of(first).is_ok());
    CRUCIBLE_TEST_ASSERT(kCtx, fp::wait_within(std::move(owner), fp::WaitLimit{1})
                                   .expect("the test waits for its child")
                                   .is_signaled_by(fp::kLimitSignal));
    CRUCIBLE_TEST_ASSERT(kCtx, lock_of(second).is_ok() && lock_of(third).is_ok()
                                   && "a living child keeps no lock of its killed parent");
    make_sign(first, "end");
    wait_for_sign(first, "left", test);
}

// A lock or a read of the type that fails gives no lock, and the refusal holds the
// errno.  The directory is free after it.  A file system with no lock service gives
// enolck.
void check_a_failed_call() {
    fs::TemporaryDirectory const dir = make_owner();
    auto const refuses = [&dir](fs::DirectoryLockCall call, Errno failure) {
        fs::DirectoryLockFaultScope const fault = fs::DirectoryLockFaultScope::arm(kCtx, call, failure);
        return is_refused_with(lock_of(dir), fs::LockRefusal::failed, failure);
    };
    CRUCIBLE_TEST_ASSERT(kCtx, refuses(fs::DirectoryLockCall::lock, Errno::enolck));
    CRUCIBLE_TEST_ASSERT(kCtx, refuses(fs::DirectoryLockCall::lock, Errno::eio));
    CRUCIBLE_TEST_ASSERT(kCtx, refuses(fs::DirectoryLockCall::file_system_type, Errno::eio));
    CRUCIBLE_TEST_ASSERT(kCtx, lock_of(dir).is_ok());
}

// A process holds kUnsharedHandles locks at most.  The next mint gives emfile, and the
// end of one lock makes room for it.
void check_the_table_of_the_locks() {
    constexpr std::uint32_t kMostLocks = ::fixy::os::kUnsharedHandles;
    fs::TemporaryDirectory const dir = make_owner();
    auto const lock_entry = [&dir](std::uint64_t number) {
        ::foundation::os::PathText<32> name{};
        name.append_decimal(number).expect("the name of an entry fits its text");
        static_cast<void>(fs::make_directory_at(kCtx, dir.ref(), name.c_text()).is_ok());
        fs::DirectoryHandle const entry =
            fs::open_directory_at(kCtx, dir.ref(), name.c_text()).expect("the test opens its entry");
        return fs::mint_directory_lock(kCtx, entry.ref(), fs::LockReach::local_file_system);
    };
    {
        ::fixy::FixedList<fs::DirectoryLock, kMostLocks> locks{};
        for (std::uint64_t number = 0; number < kMostLocks; ++number) {
            CRUCIBLE_TEST_ASSERT(kCtx, locks.append(lock_entry(number).expect("the table has a free cell")).is_ok());
        }
        CRUCIBLE_TEST_ASSERT(kCtx, is_refused_with(lock_entry(kMostLocks), fs::LockRefusal::failed, Errno::emfile));
    }
    CRUCIBLE_TEST_ASSERT(kCtx, lock_entry(kMostLocks).is_ok());
}

// The directory of the process in the proc file system, which the list of the local
// ones does not name.  The mint refuses it, and it gives the one lock to a caller
// that states one machine and one mount.
void check_a_file_system_that_is_not_local() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    fs::ProcRoot const proc = fs::open_proc_root(kCtx, roots.ref()).expect("the set of the test holds the proc root");
    ::foundation::os::PathText<32> name{};
    name.append_decimal(std::to_underlying(fp::current_process(kCtx))).expect("the id of the process fits its text");
    auto const process_directory =
        fs::open_directory_at(kCtx, proc.ref().directory(), name.c_text()).expect("the directory of the process opens");
    auto const lock_proc = [&process_directory](fs::LockReach reach) {
        return fs::mint_directory_lock(kCtx, process_directory.ref(), reach);
    };
    CRUCIBLE_TEST_ASSERT(kCtx, is_refused_with(lock_proc(fs::LockReach::local_file_system), fs::LockRefusal::not_local,
                                               Errno::eopnotsupp));
    LockResult const stated = lock_proc(fs::LockReach::stated_one_machine_and_mount);
    CRUCIBLE_TEST_ASSERT(kCtx, stated.is_ok());
    CRUCIBLE_TEST_ASSERT(kCtx, is_refused_with(lock_proc(fs::LockReach::stated_one_machine_and_mount),
                                               fs::LockRefusal::in_use, Errno::eagain));
}

// The borrow of a handle that holds no directory gives ebadf.
void check_an_empty_directory() {
    fs::DirectoryHandle const none{};
    CRUCIBLE_TEST_ASSERT(kCtx,
                         is_refused_with(fs::mint_directory_lock(kCtx, none.ref(), fs::LockReach::local_file_system),
                                         fs::LockRefusal::failed, Errno::ebadf));
}

}  // namespace

int main() {
    check_one_owner();
    check_a_move_takes_the_lock();
    check_a_child_does_not_own_the_lock();
    check_the_end_of_an_owner_with_a_child();
    check_a_killed_owner();
    check_a_killed_owner_with_a_child();
    check_more_locks_beside_a_fork();
    check_a_failed_call();
    check_the_table_of_the_locks();
    check_a_file_system_that_is_not_local();
    check_an_empty_directory();
    ::fixy::check::pass(kCtx, "test_os_directory_lock: passed\n");
    return 0;
}
