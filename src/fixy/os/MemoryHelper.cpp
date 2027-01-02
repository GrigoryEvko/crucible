// The bodies of the memory helper of the process (fixy/os/MemoryHelper.h).

#include <fixy/os/MemoryHelper.h>

#include <fixy/Ctx.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/Cgroup.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/Futex.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Pages.h>
#include <fixy/os/Process.h>
#include <fixy/os/RawThread.h>
#include <fixy/os/ReturnBudget.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Signal.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Root.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Text.h>
#include <foundation/core/Values.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/EventFiles.h>
#include <foundation/os/File.h>
#include <foundation/os/Fork.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/ProcessBarrier.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/Syscall.h>
#include <foundation/os/ThreadExit.h>
#include <foundation/os/Vdso.h>
#include <foundation/reflect/TypeList.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::pages::detail {

// The calls that this file issues with no context, because a take of the allocator, a start step, a hook of a
// fork and a hook of the end of a thread have none: the waits on the two words, their wakes, the read of the
// policy of a thread, the read of the CPUs, the read of the thread id, and the CPUs, the name and the slice of the
// helper.
using helper_syscall_atoms =
    ::foundation::reflect::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::futex>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getattr>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_setattr>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getaffinity>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_setaffinity>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::gettid>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::prctl>>;

}  // namespace fixy::pages::detail

// The alias is the grant set of this file (the grant sets of fixy/os/GrantKey.h).
template <>
struct fixy::GrantSet<fixy::pages::detail::helper_syscall_atoms> final {
    static constexpr bool is_stated = true;
};

namespace fixy::pages::detail {

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace os = ::foundation::os;
using ::fixy::futex::Deadline;
using ::fixy::futex::StateWord;
using ::fixy::futex::WaitEnd;
using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::alloc::MemoryHelperTurn;
using ::foundation::alloc::MemoryHelperTurnProof;

constexpr ::fixy::thread::ThreadName kHelperName{"crucible-memory"};

// The time that the scheduler gives to the helper at one time beside another thread of its CPU: 0.1 ms, the least
// that Linux gives.
constexpr std::uint64_t kHelperSlice = 100000;
// The slice of a thread that asks for none, in the words of the kernel.
constexpr std::uint64_t kHostSlice = 0;
// The sleep of an answer to a hit while another thread is inside of a step of the purge, in nanoseconds.
constexpr std::uint64_t kSleepBesideAStep = 10000;
// The sleep of the helper between its start and the one of the watch of the limits: 10 ms.
constexpr std::uint64_t kSleepBeforeTheWatch = 10000000;

// The CPU of a starter that the kernel does not tell.  No mask holds it.
constexpr std::uint32_t kNoCpu = ~std::uint32_t{0};

[[nodiscard]] ::fixy::futex::FutexKey futex_key() noexcept {
    return ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex, helper_syscall_atoms>();
}

// Sleeps while the word of the turn holds expected, until a wake.
void sleep_on_turn(StateWord<HelperTurn>& word, HelperTurn expected) noexcept {
    static_cast<void>(::fixy::futex::detail::wait_on(futex_key(), word, expected, core::Option<Deadline>{})
                          .expect("the kernel lets a thread sleep on the turn of the memory helper"));
}

void wake_for_turn(StateWord<HelperTurn> const& word) noexcept {
    static_cast<void>(::fixy::futex::detail::wake_waiters(futex_key(), word, ::fixy::futex::detail::kAllWaiters)
                          .expect("the kernel wakes the threads that sleep on the turn of the memory helper"));
}

}  // namespace

void run_memory_helper_() noexcept;

}  // namespace fixy::pages::detail

namespace fixy::pages {

::fixy::futex::WaitEnd
MemoryHelperThread::sleep_while(::fixy::futex::FutexKey key, MemoryHelperRun expected,
                                ::foundation::core::Option<::fixy::futex::Deadline> deadline) noexcept {
    return ::fixy::futex::detail::wait_on(key, run_, expected, std::move(deadline))
        .expect("the kernel lets a thread sleep on the state of the memory helper");
}

void MemoryHelperThread::wake_sleepers(::fixy::futex::FutexKey key) const noexcept {
    static_cast<void>(::fixy::futex::detail::wake_waiters(key, run_, ::fixy::futex::detail::kAllWaiters)
                          .expect("the kernel wakes the threads that sleep on the state of the memory helper"));
}

}  // namespace fixy::pages

// The turn of the memory helper (fixy/os/MemoryHelper.h).  A body gets the proof for its call,
// and no other code makes one.  The home row of utils/rule-table.txt names this file as the one home of the
// class.
class foundation::alloc::MemoryHelperTurn final : ::foundation::NoObject<MemoryHelperTurn> {
    using Turn = ::fixy::pages::detail::HelperTurn;

public:
    // Waits for the turn, and runs body with it.
    template <class Body>
    static void run_with(Body const& body) noexcept {
        ::fixy::futex::StateWord<Turn>& word = word_();
        // A thread that slept marks the word again, because one more thread can sleep.
        if (!word.try_move_acq_rel(Turn::free, Turn::taken)) {
            while (word.exchange_acq_rel(Turn::waited) != Turn::free)
                ::fixy::pages::detail::sleep_on_turn(word, Turn::waited);
        }
        body(MemoryHelperTurnProof{});
        give_();
    }

    // Runs body when no other thread has the turn, and gives false else.
    template <class Body>
    [[nodiscard]] static bool try_run_with(Body const& body) noexcept {
        if (!word_().try_move_acq_rel(Turn::free, Turn::taken)) return false;
        body(MemoryHelperTurnProof{});
        give_();
        return true;
    }

    // Runs body in a child of a fork, on its one thread.  A thread of the parent that had the turn is not in the
    // child, so the child waits for none, and it leaves the turn free.
    template <class Body>
    static void run_in_child(Body const& body) noexcept {
        body(MemoryHelperTurnProof{});
        word_().store_release(Turn::free);
    }

    // True while no thread has the turn.
    [[nodiscard]] static bool is_free() noexcept { return word_().load_acquire() == Turn::free; }

    [[nodiscard]] static constexpr ::fixy::thread::RawThreadKey
    thread_key(MemoryHelperTurnProof const& /*turn*/) noexcept {
        return ::fixy::thread::RawThreadKey{};
    }

private:
    [[nodiscard]] static ::fixy::futex::StateWord<Turn>& word_() noexcept {
        return ::fixy::pages::detail::memory_helper_cell.turn.word_;
    }

    static void give_() noexcept {
        ::fixy::futex::StateWord<Turn>& word = word_();
        if (word.exchange_acq_rel(Turn::free) == Turn::waited) ::fixy::pages::detail::wake_for_turn(word);
    }
};

namespace fixy::pages::detail {

namespace {

// ── The side of the thread with the turn ───────────────────────────────

// Joins a thread that wrote ended, and does nothing for no thread.  Such a thread waits for nothing after its
// last look, so its exit needs only a CPU.  The caller sleeps until then, so it gives that thread the CPU, also
// when the caller has a real-time policy.  One thread joins a handle, and it drops the handle after.
void join_ended(::fixy::thread::RawThreadKey key, MemoryHelperThread::Handle handle) noexcept {
    for (std::uint64_t const ended : handle) {
        int const code = ::fixy::thread::detail::join_thread(key, ended);
        CRUCIBLE_FATAL_INVARIANT(code == 0);
    }
}

[[nodiscard]] std::uint32_t own_thread_id() noexcept {
    return std::to_underlying(::fixy::process::detail::current_thread_(
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::gettid, helper_syscall_atoms>()));
}

// True while the kernel counts the thread: a joined thread is in its exit for some microseconds more.
[[nodiscard]] bool is_counted_by_kernel(std::uint32_t thread) noexcept {
    os::KernelSchedAttr attributes{};
    long const word = os::raw_syscall(
        ::fixy::granted_call(
            ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_getattr, helper_syscall_atoms>()),
        thread, static_cast<void const*>(&attributes), os::kSchedAttrSize, 0U);
    return os::result_of(word).is_ok();
}

// The sleeps of a wait for the exit of a joined thread.  The first one is 20 us, and each next one is twice as
// long, up to 1 ms.  The wait ends after some seconds, because a later thread can get the id.
constexpr std::uint64_t kFirstExitSleep = 20000;
constexpr std::uint64_t kLongestExitSleep = 1000000;
constexpr std::uint32_t kMostExitSleeps = 4000;

// Waits until the kernel counts a joined thread no more, for a thread id of zero not at all.  A helper that is the
// last thread of its process runs the exit functions of the program, and it does not wait for itself.
void wait_for_exit_in_kernel(std::uint32_t thread_id, eff::cap::Nondet nondet) noexcept {
    if (thread_id == 0 || thread_id == own_thread_id()) return;
    std::uint64_t sleep = kFirstExitSleep;
    StateWord<HelperTurn> nobody_wakes{HelperTurn::free};
    for (std::uint32_t slept = 0; slept < kMostExitSleeps; ++slept) {
        if (!is_counted_by_kernel(thread_id)) return;
        core::Option<Deadline> end = Deadline::from_now(nondet, sleep);
        if (end.is_none()) return;
        static_cast<void>(::fixy::futex::detail::wait_on(futex_key(), nobody_wakes, HelperTurn::free, std::move(end))
                              .expect("the kernel lets a thread sleep until a deadline"));
        sleep = sleep < kLongestExitSleep / 2 ? 2 * sleep : kLongestExitSleep;
    }
}

// The cores of a process with that mask, or unread when only the CPU limit can tell them (the cores).
[[nodiscard]] HelperCores cores_of_mask(AffinityMask const& mask) noexcept {
    return mask.popcount() == 1 ? HelperCores::one : HelperCores::unread;
}

// The cores of the process.  The first call with a mask of two CPUs or more reads the CPU limit.  Two calls at
// one time can both read it.
[[nodiscard]] CRUCIBLE_COLD HelperCores settle_cores() noexcept {
    core::Atomic<HelperCores>& cores = memory_helper_cell.cores;
    HelperCores const seen = cores.load_acquire();
    if (seen != HelperCores::unread) return seen;
    HelperCores const read =
        ::fixy::cgroup::detail::has_less_cpu_time_than_(2) ? HelperCores::one : HelperCores::two_or_more;
    cores.store_release(read);
    return read;
}

// True when the setting permits no helper in this process (the setting).  A helper that starts later reads the CPU
// limit itself, so only a helper that runs makes this thread read it.
[[nodiscard]] bool has_setting_with_no_helper(MemoryHelper setting) noexcept {
    if (setting != MemoryHelper::automatic) return setting == MemoryHelper::off;
    HelperCores const cores = memory_helper_cell.thread.run() == MemoryHelperRun::runs
                                ? settle_cores()
                                : memory_helper_cell.cores.load_acquire();
    return cores == HelperCores::one;
}

[[nodiscard]] bool is_automatic() noexcept {
    return memory_helper_cell.setting.load_acquire() == MemoryHelper::automatic;
}

// The held bytes that end a helper, for the present setting (the life).
[[nodiscard]] core::ByteCount end_bytes() noexcept { return is_automatic() ? kAutomaticEndBytes : kHelperEndBytes; }

void* run_on_helper_thread(void* /*argument*/) noexcept {
    run_memory_helper_();
    return nullptr;
}

// The policy of a helper that the calling thread starts, or none when the kernel does not tell the one of the
// caller.
[[nodiscard]] core::Option<::fixy::thread::StartPolicy> policy_of_helper() noexcept {
    return ::fixy::sched::detail::sched_getattr_sys(
               ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_getattr, helper_syscall_atoms>())
        .ok()
        .map(
            [](os::KernelSchedAttr attributes) noexcept { return ::fixy::thread::start_policy_of(attributes.policy); });
}

// The CPUs that the calling thread can use, or an empty mask when the kernel does not tell them.
[[nodiscard]] AffinityMask read_own_cpus() noexcept {
    return ::fixy::detail::sched_getaffinity_sys(
               ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_getaffinity, helper_syscall_atoms>())
        .value_or(AffinityMask{});
}

// Gives the helper the CPUs of the process without the one of its starter, or each CPU of a process with one (the
// thread).  The helper makes the call itself, because a starter that gives a thread another CPU waits about 0.2 ms
// for the move.  A refusal leaves the helper the CPUs of its starter.
void leave_the_cpu_of_the_starter() noexcept {
    MemoryHelperCell const& cell = memory_helper_cell;
    AffinityMask const others =
        cell.cpus_of_process.without(::foundation::algebra::lattices::CpuIndex{cell.cpu_of_starter.load_acquire()});
    AffinityMask const wanted = others.is_empty() ? cell.cpus_of_process : others;
    if (wanted.is_empty()) return;
    static_cast<void>(::fixy::detail::sched_setaffinity_sys(
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_setaffinity, helper_syscall_atoms>(), wanted,
        ::fixy::detail::PinRecord::no_event));
}

// Starts the thread of the helper, and gives its handle, or none when the host refuses the start.
[[nodiscard]] MemoryHelperThread::Handle start_thread_of_helper(MemoryHelperTurnProof const& turn) noexcept {
    core::Option<::fixy::thread::StartPolicy> found = policy_of_helper();
    // The new thread inherits the mask.
    ::fixy::signal::HeldSignals const signals = ::fixy::signal::HeldSignals::hold_on_calling_thread();
    if (found.is_none() || !signals.are_held()) return core::none;
    memory_helper_cell.cpu_of_starter.store_release(os::read_current_cpu_place().match(
        [](os::CpuPlace place) noexcept { return place.cpu; }, [](os::Errno) noexcept { return kNoCpu; }));
    std::uint64_t handle = 0;
    auto start_one = [&handle](::fixy::thread::detail::StartAttributes& attributes) noexcept -> int {
        return ::fixy::thread::detail::start_thread(attributes, handle, &run_on_helper_thread, nullptr);
    };
    int const code = ::fixy::thread::detail::with_start_attributes(
        MemoryHelperTurn::thread_key(turn), ::fixy::thread::ThreadOptions{.stack_bytes = kHelperStackBytes.raw()},
        std::move(found).expect("the test above found the policy"), ::fixy::thread::detail::AttributesCall{start_one});
    return code == 0 ? core::some(handle) : MemoryHelperThread::Handle{};
}

// The held bytes at which a start of MemoryHelper::on comes again after a refusal (the life).
[[nodiscard]] core::ByteCount next_start_bytes() noexcept {
    std::size_t const held = alloc::process_held_memory.held().raw();
    std::size_t const more = held / 4 > kHelperStartBytes.raw() ? held / 4 : kHelperStartBytes.raw();
    return core::ByteCount{held + more};
}

void answer_takes() noexcept;
void answer_large_map() noexcept;

// Lets a later take start the helper: one that maps much memory with MemoryHelper::automatic, and else each take
// past the limit.
void arm_start(MemoryHelperTurnProof const& turn, core::ByteCount limit) noexcept {
    if (is_automatic()) {
        alloc::process_held_memory.arm_large_maps(turn, &answer_large_map);
    } else {
        alloc::process_held_memory.arm(turn, limit, &answer_takes);
    }
}

// Starts the helper.  It waits for no thread (no wait of a take of fixy/os/MemoryHelper.h): the new helper joins the
// last one, whose handle it finds under the turn.
void start_helper(MemoryHelperTurnProof const& turn) noexcept {
    MemoryHelperCell& cell = memory_helper_cell;
    // Each writer of the state and of the start has the turn, and it arms a start only while no helper runs.
    // The present handle then names the thread that ended, and that thread joined the one before it.
    MemoryHelperThread& thread = cell.thread;
    MemoryHelperRun const before = thread.run();
    CRUCIBLE_FATAL_INVARIANT(before
                             == (thread.present(turn).is_some() ? MemoryHelperRun::ended : MemoryHelperRun::none));
    CRUCIBLE_FATAL_INVARIANT(thread.last(turn).is_none());
    alloc::process_held_memory.silence(turn);
    thread.set_run(turn, MemoryHelperRun::runs);
    start_thread_of_helper(turn).match(
        [&cell, &thread, &turn](std::uint64_t handle) noexcept {
            thread.keep_started(turn, handle);
            static_cast<void>(cell.starts.fetch_add_acq_rel(1));
        },
        [&cell, &thread, &turn, before]() noexcept {
            static_cast<void>(cell.refused_starts.fetch_add_acq_rel(1));
            thread.set_run(turn, before);
            arm_start(turn, next_start_bytes());
        });
}

// The start of MemoryHelper::on, whose helper can be the first thread of the base.  A helper of MemoryHelper::automatic
// never is, so its start asks for nothing.
void start_past_limit(MemoryHelperTurnProof const& turn) noexcept {
    if (!alloc::process_held_memory.is_past_limit()) return;
    prepare_first_thread_();
    start_helper(turn);
}

// The work of a take that maps kLargeMapBytes or more, with MemoryHelper::automatic (the setting).  When a different
// thread has the turn, it starts a helper itself or it changes the setting, and a later take of this kind looks again.
// The setting can change to on between the read of this start and the turn.  The thread of that change then finds no
// free turn for its last look, so this thread looks for it.
void answer_large_map() noexcept {
    if (!::fixy::thread::detail::has_started_thread()) return;
    if (alloc::process_held_memory.held() < kAutomaticStartBytes) return;
    bool const had_turn = MemoryHelperTurn::try_run_with([](MemoryHelperTurnProof const& turn) noexcept {
        if (alloc::process_held_memory.waits_for_large_map()) start_helper(turn);
    });
    if (had_turn) answer_takes();
}

// The work of each take past the limit.  A take runs it, and so does each thread that gave the turn, for the
// takes that found no free turn (the last look).
void answer_takes() noexcept {
    while (alloc::process_held_memory.is_past_limit()) {
        // The thread that has the turn looks after its end.
        if (!MemoryHelperTurn::try_run_with([](MemoryHelperTurnProof const& turn) noexcept { start_past_limit(turn); }))
            return;
    }
}

// ── The side of the helper ─────────────────────────────────────────────

// True when the helper saw the end of the first thread itself, with no hook.
[[nodiscard]] bool has_helper_seen_the_end() noexcept {
    MemoryHelperCell const& cell = memory_helper_cell;
    return cell.watch.load_acquire() == FirstThreadWatch::helper
        && cell.first_thread.load_acquire() == FirstThread::ended;
}

// Ends the helper, and lets the first take past the limit start the next one.  False when a take passed the
// limit before the last look, and the helper then goes on.
//
// A helper that saw the end of the first thread can be the last thread of the process, and the C library then
// runs the exit functions of the program on it.  Such a function can turn the helper off, so the state names no
// thread to join.  The process has no later helper.
//
// The thread that joins the helper has the turn (end_helper).  So after this function gave the turn, the helper
// waits for it no more.
[[nodiscard]] bool try_end(core::ByteCount limit) noexcept {
    MemoryHelperThread& thread = memory_helper_cell.thread;
    // Nobody looks at the memory after the end, so the purger of a pipeline makes no visit then.
    alloc::process_shortage.note_look(0, 0);
    MemoryHelperTurn::run_with([&thread, limit](MemoryHelperTurnProof const& turn) noexcept {
        if (is_memory_helper_wanted_()) arm_start(turn, limit);
        // The kernel can give the number of this thread to a thread of the program after its end.
        memory_helper_cell.waker.store_release(os::EventWaker{});
        if (has_helper_seen_the_end()) {
            thread.forget_threads(turn);
        } else {
            thread.set_run(turn, MemoryHelperRun::ended);
        }
        thread.wake_sleepers(futex_key());
    });
    bool goes_on = false;
    while (!goes_on && alloc::process_held_memory.is_past_limit()) {
        bool const had_turn =
            MemoryHelperTurn::try_run_with([&thread, &goes_on](MemoryHelperTurnProof const& turn) noexcept {
                // A next helper silences the start before it runs, and it joins this thread before it ends.  So a
                // limit that is past belongs to the end of this thread.
                goes_on = alloc::process_held_memory.is_past_limit();
                if (!goes_on) return;
                alloc::process_held_memory.silence(turn);
                thread.set_run(turn, MemoryHelperRun::runs);
            });
        // The thread that has the turn looks after its end, and it can wait for the end of this thread.
        if (!had_turn) return true;
    }
    return !goes_on;
}

// Joins the helper before this one, so one thread at a time purges, and no more than two live.  Only this thread
// joins it, so the join does not hold the turn, and a change of the setting does not wait for that exit.
void join_last_helper() noexcept {
    MemoryHelperThread& thread = memory_helper_cell.thread;
    core::Option<::fixy::thread::RawThreadKey> key{};
    MemoryHelperThread::Handle last{};
    // The starter writes the handles under the turn, so this thread waits for it here.
    MemoryHelperTurn::run_with([&thread, &key, &last](MemoryHelperTurnProof const& turn) noexcept {
        key = core::some(MemoryHelperTurn::thread_key(turn));
        last = thread.last(turn);
    });
    if (last.is_none()) return;
    join_ended(std::move(key).expect("the turn gave the key"), last);
    MemoryHelperTurn::run_with([&thread](MemoryHelperTurnProof const& turn) noexcept { thread.drop_last(turn); });
}

// True for the error of a read that finds the process or the host short of something, such as a free descriptor.
// A later look can succeed.  Each other error, such as a missing /proc, comes at each look.
[[nodiscard]] bool is_shortage(os::Errno error) noexcept {
    return error == os::Errno::emfile || error == os::Errno::enfile || error == os::Errno::enomem
        || error == os::Errno::eagain;
}

// Looks at the first thread of the process when no hook sees its end (the first thread).  The first thread
// stays in the list of the kernel as a zombie until each other thread ended.  A shortage changes nothing.  With
// each other error, the helper takes the first thread as ended, because the process would never end after it else.
template <class Ctx>
void look_at_first_thread(Ctx const& ctx) noexcept {
    MemoryHelperCell& cell = memory_helper_cell;
    if (cell.watch.load_acquire() == FirstThreadWatch::hook) return;
    // The state is the third line, and the name before it has at most 64 characters.
    core::FixedText<256> status{};
    bool const has_ended =
        os::read_file(eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                      eff::extract_bare_from_ctx<eff::Effect::Block>(ctx), "/proc/self/status", status)
            .match(
                [&status](core::Unit) noexcept {
                    return core::find(status.view(), core::TextView{"\nState:\tZ"}).is_some();
                },
                [](os::Errno error) noexcept { return !is_shortage(error); });
    if (has_ended) cell.first_thread.store_release(FirstThread::ended);
}

// Sleeps until the deadline.  False when the thread is to end.
[[nodiscard]] bool sleep_until(Deadline deadline) noexcept {
    MemoryHelperThread& thread = memory_helper_cell.thread;
    while (thread.run() == MemoryHelperRun::runs) {
        core::Option<Deadline> end = core::Option<Deadline>::some(deadline);
        if (thread.sleep_while(futex_key(), MemoryHelperRun::runs, std::move(end)) == WaitEnd::deadline_passed)
            return true;
    }
    return false;
}

// One step of the purge, which claims the purger for itself.
template <class Ctx>
[[nodiscard]] StepAnswer take_step(Ctx const& ctx, alloc::FlipNews news) noexcept {
    if (memory_helper_cell.thread.run() != MemoryHelperRun::runs) return StepAnswer{.end = StepEnd::stops};
    alloc::PurgeStep step{};
    bool const has_purger = with_host_chunk_purger(
        ctx, [&ctx, &step, news](HostChunkPurger& purger) noexcept { step = purger.step(ctx, news); });
    if (!has_purger) return StepAnswer{.end = StepEnd::has_no_purger};
    return StepAnswer{.returned = step.census.returned_bytes,
                      .end = step.progress == alloc::PurgeProgress::flipped ? StepEnd::flipped : StepEnd::carried};
}

// One step of the answer to a hit, also while another purger of the host lives (the turn of a step of
// fixy/os/ChunkPurger.h).  A step of that one gives missing pages too, so the helper sleeps for a moment and looks again.
template <class Ctx>
[[nodiscard]] StepEnd take_step_at_hit(Ctx const& ctx) noexcept {
    if (memory_helper_cell.thread.run() != MemoryHelperRun::runs) return StepEnd::stops;
    core::Option<alloc::PurgeStep> const step = try_step_at_hit_();
    if (step.is_some())
        return step.is_some_and([](alloc::PurgeStep const& taken) noexcept {
            return taken.progress == alloc::PurgeProgress::flipped;
        })
                 ? StepEnd::flipped
                 : StepEnd::carried;
    core::Option<Deadline> deadline =
        Deadline::from_now(eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx), kSleepBesideAStep);
    if (deadline.is_none()) return StepEnd::carried;
    return sleep_until(std::move(deadline).expect("the test above found a deadline")) ? StepEnd::carried
                                                                                      : StepEnd::stops;
}

// Steps with no budget until the purge gave each missing page, at most as many generations as bring a heap to rest and
// one more for its visit (the shortage of foundation/alloc/Purge.h).  Each step gives the free memory of the sources
// first, and then it visits the heaps at rest.  A flip comes only when both are not enough, and it asks each heap.  False
// when the helper is to end.
template <class Ctx>
[[nodiscard]] bool give_missing_pages(Ctx const& ctx) noexcept {
    for (std::uint32_t flips = 0; flips <= alloc::kFlipsToRest && !alloc::process_shortage.is_covered();) {
        StepEnd const end = take_step_at_hit(ctx);
        if (end == StepEnd::stops) return false;
        if (end == StepEnd::flipped) ++flips;
    }
    return true;
}

// The CPU time of the process or of the helper, or zero when the kernel does not tell it.  The process then counts as one
// that rests.
template <::fixy::ClockSource_v Source, class Ctx>
[[nodiscard]] os::Nanoseconds read_cpu_time(Ctx const& ctx) noexcept {
    return ::fixy::time::mint_clock_reader<Source>(ctx)
        .read(eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx))
        .match([](auto reading) noexcept { return os::Nanoseconds{std::move(reading).consume()}; },
               [](os::Errno) noexcept { return os::Nanoseconds{std::uint64_t{0}}; });
}

// One turn after a sleep of the elapsed time (the budget of fixy/os/ReturnBudget.h).  While memory is scarce, each heap
// hears of a flip, because a thread that works then gives its free pages back too.
template <class Ctx>
[[nodiscard]] TurnEnd take_turn(Ctx const& ctx, os::Nanoseconds elapsed) noexcept {
    ReturnRule const rule = is_automatic() ? ReturnRule::by_budget : ReturnRule::whole_generation;
    return run_turn(memory_helper_cell.budget, rule, read_cpu_time<::fixy::ClockSource_v::ProcessCpu>(ctx), elapsed,
                    [&ctx](alloc::FlipNews news) noexcept {
                        return take_step(ctx, alloc::process_shortage.is_over() ? news : alloc::FlipNews::heaps_too);
                    });
}

// Asks the kernel for a slice of so many nanoseconds for the calling thread, or for kHostSlice (the thread).  The policy
// and the nice value stay.  A kernel before 6.12 ignores the slice, and a refusal changes nothing.
void take_slice(std::uint64_t nanoseconds) noexcept {
    core::Option<os::KernelSchedAttr> const own =
        ::fixy::sched::detail::sched_getattr_sys(
            ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_getattr, helper_syscall_atoms>())
            .ok();
    for (os::KernelSchedAttr attributes : own) {
        attributes.runtime_ns = nanoseconds;
        static_cast<void>(::fixy::sched::detail::sched_setattr_sys(
            ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_setattr, helper_syscall_atoms>(),
            attributes));
    }
}

// Tells the heaps that a period passed, so the next answer to a hit knows which threads sleep (scarce memory of
// fixy/os/MemoryHelper.h).  While another purger of the host lives, that one tells its own flips.
template <class Ctx>
void tell_period(Ctx const& ctx) noexcept {
    static_cast<void>(
        with_host_chunk_purger(ctx, [&ctx](HostChunkPurger& purger) noexcept { purger.tell_period(ctx); }));
}

[[nodiscard]] os::Nanoseconds decay_of_helper() noexcept {
    std::uint64_t const stated = memory_helper_cell.decay.load_acquire();
    return stated == 0 ? kHostChunkDecay : os::Nanoseconds{stated};
}

// How a sleep of the helper ended.
enum class PeriodEnd : std::uint8_t {
    over,
    // The use of a level of the cgroup hit its limit.
    hit,
    // The thread is to end.
    stops,
    // The host gives no clock, so the helper cannot sleep for a period.
    no_clock,
    // The kernel refuses the sleep on the limits.
    refused,
};

// The sleep of the helper on the limits of the cgroup, which tells a shortage to the purger of the host, this helper or
// another one (scarce memory of fixy/os/MemoryHelper.h).  It lives in the frame of the loop of the helper.
class LimitWatch final {
public:
    // Watches each level of the cgroup.
    template <class Ctx>
    void start(Ctx const& ctx) noexcept {
        auto const io = eff::extract_bare_from_ctx<eff::Effect::IO>(ctx);
        if (files_.start(io, eff::extract_bare_from_ctx<eff::Effect::Block>(ctx)).is_err()) return;
        levels_ = ::fixy::cgroup::watch_limits(ctx, files_);
        has_limit_ = ::fixy::cgroup::has_memory_limit(ctx, levels_);
        announce();
    }

    // Lets a thread that stops the helper end the sleep.  The turn orders the write with that thread: it finds the
    // waker, or the next sleep finds the stop.
    void announce() const noexcept {
        MemoryHelperTurn::run_with([waker = files_.waker()](MemoryHelperTurnProof const& /*turn*/) noexcept {
            memory_helper_cell.waker.store_release(waker);
        });
    }

    // True when the helper can sleep on the limits.
    [[nodiscard]] bool can_sleep() const noexcept { return files_.has_started() && !is_refused_; }

    // True when a hit can come: a level had a limit at the start of the watch, or one was hit since then.  Each thread pays
    // for the news of a period, and only an answer to a hit and the ready pages read who sleeps.
    [[nodiscard]] bool needs_news_of_periods() const noexcept { return can_sleep() && has_limit_; }

    // Sleeps for the time, or up to a hit of a level with no pause.  A program can refuse the call later, with a filter.
    // Then the shortage ends, and can_sleep is false from then on.
    template <class Ctx>
    [[nodiscard]] PeriodEnd sleep(Ctx const& ctx, std::uint64_t nanoseconds) noexcept {
        for (std::uint64_t rest = nanoseconds; rest != 0;) {
            if (memory_helper_cell.thread.run() != MemoryHelperRun::runs) return PeriodEnd::stops;
            Part const part = has_hits_ ? next_part_(rest) : Part{.nanoseconds = rest, .places = levels_.places()};
            os::EventSleep const slept =
                files_.sleep(eff::extract_bare_from_ctx<eff::Effect::Block>(ctx), part.nanoseconds, part.places);
            if (slept.end == os::EventSleepEnd::event) {
                hit_ = slept.place;
                has_hits_ = true;
                has_limit_ = true;
                return PeriodEnd::hit;
            }
            if (slept.end == os::EventSleepEnd::refused) {
                is_refused_ = true;
                alloc::process_shortage.note_look(0, 0);
                return PeriodEnd::refused;
            }
            if (slept.end == os::EventSleepEnd::woken) continue;
            if (has_hits_) pass_(part.nanoseconds);
            rest -= part.nanoseconds;
        }
        if (has_hits_) end_shortage_();
        return PeriodEnd::over;
    }

    // Tells the shortage of the first answer to a hit, before the read of the pages.  False when the read comes first.
    [[nodiscard]] bool tell_first_answer() const noexcept {
        if (!meters_.at(hit_).has_to_answer_first()) return false;
        alloc::process_shortage.note_look(LimitMeter::kFirstAnswer / kPageBytes, 0);
        return true;
    }

    // Reads the pages of the level of the hit, and tells the shortage.  False when the level has enough of them.  A level
    // that tells no pages counts as one with enough of them.
    template <class Ctx>
    [[nodiscard]] bool tell_shortage(Ctx const& ctx) noexcept {
        ::fixy::cgroup::LevelPages const pages =
            ::fixy::cgroup::read_level_pages(ctx, levels_.path_of(hit_))
                .value_or(::fixy::cgroup::LevelPages{.cache = core::ByteCount{LimitMeter::kAmpleCache}});
        LimitMeter meter = meters_.at(hit_);
        std::uint64_t const reserve = meter.note_hit(pages);
        meters_.set(hit_, meter);
        alloc::process_shortage.note_look(reserve / kPageBytes, pages.offered.raw() / kPageBytes);
        return reserve != 0;
    }

    // The pages that the level of the process lacks of the ready ones (the ready pages of fixy/os/MemoryHelper.h).
    // Each program in the group counts the same pages, so they keep one amount together.  Zero with no limit, for a
    // level that tells no pages, and on a host that gives each map huge pages.  Complexity: no read with no limit, and
    // else the read of the level and of one small file.
    template <class Ctx>
    [[nodiscard]] std::uint64_t missing_ready_pages(Ctx const& ctx) const noexcept {
        if (!needs_news_of_periods()) return 0;
        for (os::EventPlace const place : meters_.indices()) {
            if (!levels_.has_level_at(place)) continue;
            ::fixy::cgroup::LevelPages const pages =
                ::fixy::cgroup::read_level_pages(ctx, levels_.path_of(place))
                    .value_or(::fixy::cgroup::LevelPages{.cache = core::ByteCount{LimitMeter::kAmpleCache}});
            std::uint64_t const missing = LimitMeter::missing_ready(pages) / kPageBytes;
            bool const has_huge_heaps = missing != 0 && read_thp_mode(ctx).ok().is_some_and([](ThpMode mode) noexcept {
                return mode == ThpMode::always;
            });
            return has_huge_heaps ? 0 : missing;
        }
        return 0;
    }

private:
    static constexpr std::uint64_t kPageBytes = 4096;

    // The part of a sleep up to the end of the next pause, and the levels with no pause.
    struct Part final {
        std::uint64_t nanoseconds = 0;
        os::EventPlaces places{};
    };
    [[nodiscard]] Part next_part_(std::uint64_t rest) const noexcept {
        Part part{.nanoseconds = rest};
        for (os::EventPlace const place : meters_.indices()) {
            if (!levels_.has_level_at(place)) continue;
            std::uint64_t const pause = meters_.at(place).pause_left();
            if (pause == 0) part.places.set(place);
            if (pause != 0) part.nanoseconds = core::min(part.nanoseconds, pause);
        }
        return part;
    }

    void pass_(std::uint64_t nanoseconds) noexcept {
        for (os::EventPlace const place : meters_.indices())
            meters_.update(place, [nanoseconds](LimitMeter& meter) noexcept { meter.pass(nanoseconds); });
    }

    // A whole sleep went by with no hit of a level that has no pause.
    void end_shortage_() noexcept {
        has_hits_ = false;
        for (os::EventPlace const place : meters_.indices()) {
            meters_.update(place, [](LimitMeter& meter) noexcept { meter.note_quiet_sleep(); });
            has_hits_ = has_hits_ || meters_.at(place).pause_left() != 0;
        }
        alloc::process_shortage.note_look(0, 0);
    }

    // False while each meter is a new one and no shortage stands.  Then a sleep reads no meter.
    bool has_hits_ = false;
    bool is_refused_ = false;
    // A limit that a program writes after the start of the watch shows at its first hit.
    bool has_limit_ = false;
    os::EventFiles files_{};
    ::fixy::cgroup::WatchedLevels levels_{};
    core::FixedArray<LimitMeter, os::kMostEventFiles> meters_{};
    // The level of the last hit.
    os::EventPlace hit_{core::StaticIndex<0>{}};
};

template <class Ctx>
[[nodiscard]] PeriodEnd sleep_for_period(Ctx const& ctx, std::uint64_t period, LimitWatch& watch) noexcept {
    if (watch.can_sleep()) {
        PeriodEnd const slept = watch.sleep(ctx, period);
        if (slept != PeriodEnd::refused) return slept;
    }
    core::Option<Deadline> deadline = Deadline::from_now(eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx), period);
    if (deadline.is_none()) return PeriodEnd::no_clock;
    return sleep_until(std::move(deadline).expect("the test above found a deadline")) ? PeriodEnd::over
                                                                                      : PeriodEnd::stops;
}

// The answer to a hit: the first pages, the read of the level, and then the other pages that are missing.  The budget
// neither counts nor bounds it, and the pace of the turns does not hear of it.
template <class Ctx>
void answer_hit(Ctx const& ctx, LimitWatch& watch) noexcept {
    if (watch.tell_first_answer() && !give_missing_pages(ctx)) return;
    if (watch.tell_shortage(ctx)) static_cast<void>(give_missing_pages(ctx));
}

// Offers the pages that are missing of the ready ones, after a period (the ready pages of fixy/os/MemoryHelper.h).  It
// returns no memory of the sources, so the budget does not hear of it.  Another purger of the host keeps its claim, and
// while it is inside of a step, the offer waits for the next period.  Complexity: two clocks while the program rests, and
// else the reads of missing_ready_pages and the visits of the heaps that did not give yet.
template <class Ctx>
void offer_ready_pages(Ctx const& ctx, LimitWatch const& watch, RestMeter& rest) noexcept {
    if (!watch.needs_news_of_periods()) return;
    os::Nanoseconds const whole = read_cpu_time<::fixy::ClockSource_v::ProcessCpu>(ctx);
    rest.pass_period(core::saturating_sub(whole, read_cpu_time<::fixy::ClockSource_v::ThreadCpu>(ctx)));
    if (rest.has_settled()) return;
    std::uint64_t missing = watch.missing_ready_pages(ctx);
    while (missing != 0 && memory_helper_cell.thread.run() == MemoryHelperRun::runs) {
        core::Option<alloc::PurgeStep> offered = try_offer_ready_(core::ElementCount{missing});
        bool const has_turn = offered.is_some();
        alloc::PurgeStep const step =
            std::move(offered).value_or(alloc::PurgeStep{.progress = alloc::PurgeProgress::flipped});
        // The end of a step of another purger is no run of a thread that the meter has to see, so the helper looks again.
        if (!has_turn || step.census.offered_pages.raw() != 0) rest.note_change();
        if (step.progress == alloc::PurgeProgress::flipped) return;
        missing = core::saturating_sub(missing, std::uint64_t{step.census.offered_pages.raw()});
    }
}

template <class Ctx>
void run_periods(Ctx const& ctx) noexcept {
    os::Nanoseconds const decay = decay_of_helper();
    TurnPace pace{};
    // A helper without the hook of the first thread can be the last thread of its process.  It then runs the exit functions
    // of the program, which need the descriptors of the program, so it takes no table of its own (the first thread).
    bool can_start_watch = memory_helper_cell.watch.load_acquire() == FirstThreadWatch::hook;
    bool has_barrier = false;
    LimitWatch watch{};
    RestMeter rest{};
    // The one read of the held bytes in a turn, because a take writes them.
    auto const has_work = []() noexcept {
        return is_memory_helper_wanted_() && alloc::process_held_memory.held() >= end_bytes()
            && memory_helper_cell.thread.run() == MemoryHelperRun::runs;
    };
    // With one core, the helper ends before its first period, and it lets no take start a next one (the cores).
    if (is_automatic()) static_cast<void>(settle_cores());
    if (!is_memory_helper_wanted_() && try_end(kHelperStartBytes)) return;
    // The start of the watch comes after a short sleep, so a short program does not pay for it.
    bool const has_slept =
        sleep_for_period(ctx, core::min(kSleepBeforeTheWatch, decay.raw()), watch) == PeriodEnd::over;
    if (has_slept && can_start_watch && has_work()) {
        can_start_watch = false;
        watch.start(ctx);
    }
    for (;;) {
        os::Nanoseconds const sleep{pace.decays() * decay.raw()};
        PeriodEnd const slept = sleep_for_period(ctx, sleep.raw(), watch);
        if (slept == PeriodEnd::no_clock) {
            if (try_end(next_start_bytes())) return;
            continue;
        }
        if (slept == PeriodEnd::hit) {
            answer_hit(ctx, watch);
            rest.note_change();
        }
        if (slept == PeriodEnd::over) {
            // The scheduler fixes the deadline of a thread when it wakes, with the slice that it slept with.  So the
            // helper sleeps with the slice of the host, and an answer to a hit has the CPU for the visit of a heap.
            take_slice(kHelperSlice);
            pace.note(take_turn(ctx, sleep));
            take_slice(kHostSlice);
            // A thread that wakes waits for the visit of its heap, so this visit has the slice of the host too.
            offer_ready_pages(ctx, watch, rest);
        }
        look_at_first_thread(ctx);
        if (has_work()) {
            // The allocator can hold less at the first look and more now.
            if (core::exchange(can_start_watch, false)) watch.start(ctx);
            // The kernel registers a process with many threads only after each CPU passed through its scheduler.  The
            // sleep for it takes some milliseconds, which a visit after a hit does not have.  Nothing ends that sleep
            // early, also not the end of the process, so a program that ends in its first period does not meet it.
            if (slept == PeriodEnd::over && watch.can_sleep() && !core::exchange(has_barrier, true))
                static_cast<void>(os::register_process_barrier().is_ok());
            // A turn of MemoryHelper::on asks the heaps at its flip, so they hear of each period.
            if (slept == PeriodEnd::over && is_automatic() && watch.needs_news_of_periods()) tell_period(ctx);
            continue;
        }
        if (try_end(kHelperStartBytes)) return;
        watch.announce();
    }
}

// ── The changes of a thread of the program ─────────────────────────────

// Lets the takes start a helper, when the setting and the first thread permit it.  A thread that is to end reads
// both at its end.
void arm_takes(MemoryHelperTurnProof const& turn) noexcept {
    MemoryHelperRun const seen = memory_helper_cell.thread.run();
    if (is_memory_helper_wanted_() && (seen == MemoryHelperRun::none || seen == MemoryHelperRun::ended))
        arm_start(turn, kHelperStartBytes);
}

// Ends the helper that runs, joins it, and lets no take start one.  The caller changed the setting or the first
// thread before, so a helper at its end arms no start.  Gives the thread id of the last helper, or zero when
// a later setting let a next one run.
std::uint32_t end_helper() noexcept {
    MemoryHelperThread& thread = memory_helper_cell.thread;
    std::uint32_t ended = 0;
    MemoryHelperTurn::run_with([&thread](MemoryHelperTurnProof const& turn) noexcept {
        if (is_memory_helper_wanted_()) return;
        alloc::process_held_memory.silence(turn);
        if (thread.run() != MemoryHelperRun::runs) return;
        thread.set_run(turn, MemoryHelperRun::stops);
        thread.wake_sleepers(futex_key());
        // The helper takes the turn before it ends, so its files are open here.  With no /proc, it sees the stop at the
        // end of its period.
        static_cast<void>(os::detail::wake_event_sleeper_(memory_helper_cell.waker.load_acquire()).is_ok());
    });
    answer_takes();
    // The helper takes the turn at its end, so this thread gives the turn before it waits.
    while (thread.run() == MemoryHelperRun::stops)
        static_cast<void>(thread.sleep_while(futex_key(), MemoryHelperRun::stops, core::Option<Deadline>{}));
    MemoryHelperTurn::run_with([&thread, &ended](MemoryHelperTurnProof const& turn) noexcept {
        if (thread.run() == MemoryHelperRun::ended) {
            join_ended(MemoryHelperTurn::thread_key(turn), thread.present(turn));
            thread.drop_present(turn);
            thread.set_run(turn, MemoryHelperRun::none);
        }
        // No helper starts while this thread has the turn, so the id names the helper that this thread or
        // another one joined.
        if (thread.run() == MemoryHelperRun::none) ended = memory_helper_cell.thread_id.load_acquire();
    });
    answer_takes();
    return ended;
}

// The hook of the end of the first thread (the first thread).  The process goes on with its other threads, and
// it must end with the last one of them.
void end_helper_with_first_thread() noexcept {
    memory_helper_cell.first_thread.store_release(FirstThread::ended);
    static_cast<void>(end_helper());
}

#if defined(__SANITIZE_THREAD__)
// Ends the helper at the exit of the process (the end of the process).  Each library that holds the base runs
// it, and the first one leaves no helper for the next ones.
[[gnu::destructor]] void end_helper_at_exit() noexcept {
    memory_helper_cell.setting.store_release(MemoryHelper::off);
    static_cast<void>(end_helper());
}
#endif

// Registers that hook when the calling thread is the first one of the process, and leaves the look to the
// helper else.
void watch_first_thread() noexcept {
    bool const has_hook =
        ::fixy::process::is_process_main_thread() && os::has_thread_exit_key()
        && os::run_at_thread_exit(os::ThreadExitPlace::memory_helper, &end_helper_with_first_thread).is_ok();
    memory_helper_cell.watch.store_release(has_hook ? FirstThreadWatch::hook : FirstThreadWatch::helper);
}

// True for a child whose state is right as the fork left it: the setting is the one of the start, no helper of the
// parent ever started, no thread had the turn, the thread that forked has the hook of the first thread, and it has
// the CPUs of the process.
[[nodiscard]] bool is_child_ready(AffinityMask const& own_cpus) noexcept {
#if defined(__SANITIZE_THREAD__)
    // The child gets no helper there, so its hook silences the start.
    static_cast<void>(own_cpus);
    return false;
#else
    MemoryHelperCell const& cell = memory_helper_cell;
    bool const had_no_helper = is_automatic() && cell.starts.load_acquire() == 0
                            && cell.refused_starts.load_acquire() == 0 && cell.thread.run() == MemoryHelperRun::none
                            && cell.first_thread.load_acquire() == FirstThread::lives;
    // A change of the setting writes the setting first, and then the start.  So a fork between the two leaves the start
    // of the setting before.
    alloc::HeldMemory const& held = alloc::process_held_memory;
    bool const has_own_start = held.waits_for_large_map() == is_memory_helper_wanted_() && !held.waits_for_limit();
    return had_no_helper && has_own_start && MemoryHelperTurn::is_free() && purger_claim_cell.holder.load_acquire() == 0
        && os::has_hook_at_thread_exit(os::ThreadExitPlace::memory_helper) && own_cpus == cell.cpus_of_process;
#endif
}

// The child hook of a fork (the fork).  Each first write of a child to a page copies the page, about 2 us, so a
// child that is ready writes nothing.
void begin_in_child() noexcept {
    MemoryHelperCell& cell = memory_helper_cell;
    AffinityMask const own_cpus = read_own_cpus();
    if (is_child_ready(own_cpus)) return;
    free_purger_claim_of_lost_thread_();
    cell.starts.store_release(0);
    cell.refused_starts.store_release(0);
    cell.thread_id.store_release(0);
    cell.first_thread.store_release(FirstThread::lives);
    cell.budget = ReturnBudget{};
    // The helper of the parent sleeps on files that the child does not have, and the child has no helper that ends the
    // shortage.
    cell.waker.store_release(os::EventWaker{});
    alloc::process_shortage.note_look(0, 0);
    cell.cpus_of_process = own_cpus;
    cell.cores.store_release(cores_of_mask(cell.cpus_of_process));
    watch_first_thread();
    MemoryHelperTurn::run_in_child([&cell](MemoryHelperTurnProof const& turn) noexcept {
        cell.thread.forget_threads(turn);
        alloc::process_held_memory.silence(turn);
#if !defined(__SANITIZE_THREAD__)
        arm_takes(turn);
#endif
    });
    // A child that lives from the free memory of its parent maps nothing, so its next take of a large block looks at the
    // limit, as its first take of a span does.
    if (alloc::process_held_memory.is_past_limit()) alloc::process_large_blocks.let_next_take_look();
}

}  // namespace

void run_memory_helper_() noexcept {
    leave_the_cpu_of_the_starter();
    ::fixy::signal::open_fault_signals();
    ::fixy::thread::detail::name_calling_thread_sys(
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::prctl, helper_syscall_atoms>(), kHelperName);
    ::fixy::BgLoadCtx const ctx{eff::host::BackgroundOwner::mint_background_context()};
    std::uint32_t const last = memory_helper_cell.thread_id.exchange_acq_rel(own_thread_id());
    join_last_helper();
    // A setting to off waits for the exit of this thread alone, so the one before it is out here.
    wait_for_exit_in_kernel(last, eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx));
    run_periods(ctx);
}

void set_memory_helper_(MemoryHelper setting, eff::cap::Nondet nondet) noexcept {
    MemoryHelperCell& cell = memory_helper_cell;
    cell.setting.store_release(setting);
    if (has_setting_with_no_helper(setting)) {
        std::uint32_t const ended = end_helper();
        wait_for_exit_in_kernel(ended, nondet);
        // A later thread can get the id, and the next off must not wait for that one.
        static_cast<void>(cell.thread_id.cas_acq_rel(ended, 0U));
        return;
    }
    MemoryHelperTurn::run_with([](MemoryHelperTurnProof const& turn) noexcept { arm_takes(turn); });
    answer_takes();
}

// Each library that holds the base runs the step, and the state is one for the process.  So a step after the
// first one changes nothing.
void prepare_memory_helper_at_start_() noexcept {
    MemoryHelperCell& cell = memory_helper_cell;
    if (cell.is_prepared.exchange_acq_rel(1) != 0) return;
    cell.cpus_of_process = read_own_cpus();
    cell.cores.store_release(cores_of_mask(cell.cpus_of_process));
    os::register_fork_hooks(os::ForkHooks{.prepare = nullptr, .parent = nullptr, .child = &begin_in_child})
        .expect("the C library registers the fork handlers");
    watch_first_thread();
    MemoryHelperTurn::run_with([](MemoryHelperTurnProof const& turn) noexcept { arm_takes(turn); });
    answer_takes();
}

}  // namespace fixy::pages::detail
