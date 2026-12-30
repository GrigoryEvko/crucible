// The door of fixy/os/ThreadTasks.h.  The raw start and the raw join of a thread
// come from fixy/os/RawThread.h, whose source is the one owner of <pthread.h>.
// A call of <pthread.h> gives its error number as its result, and the
// asm-generic numbers of foundation::os::Errno are the numbers of the C library
// on x86_64 and aarch64.

#include <fixy/os/ThreadTasks.h>

#include <fixy/atoms/Syscall.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/Futex.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/RawThread.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Signal.h>
#include <fixy/os/StartReport.h>
#include <foundation/NoObject.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/Root.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Report.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/GuardedRegion.h>
#include <foundation/os/PrctlWords.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/Syscall.h>
#include <foundation/os/ThreadExit.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>
#include <foundation/reflect/TypeList.h>

#include <cstddef>
#include <cstdint>

namespace fixy::thread::detail {

// The calls that the door issues with no context: the read of the policy of
// the starter at each start, the read and the change of its mask for the threads
// that talk, the wait and the wake of a start gate (the wait at a start gate of
// fixy/os/ThreadTasks.h), the wake at the end of a thread that kept a report
// (fixy/os/StartReport.h), and the name and the timer slack of a thread at its
// start.  The keys come from this grant set.
using start_syscall_atoms =
    ::foundation::reflect::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getattr>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getaffinity>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_setaffinity>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::futex>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::prctl>>;

}  // namespace fixy::thread::detail

// The alias is the grant set of this file (the grant sets of
// fixy/os/GrantKey.h).
template <>
struct fixy::GrantSet<fixy::thread::detail::start_syscall_atoms> final {
    static constexpr bool is_stated = true;
};

namespace fixy::thread::detail {

// The place of the calling thread, or null for a thread that the door gave no mask
// (the threads that talk of fixy/os/ThreadTasks.h).  The place is in the frame of the
// call that started the thread, which waits until the thread ended.
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local ThreadPlace const* own_place = nullptr;

namespace {

using ::foundation::algebra::lattices::AffinityLattice;
using ::foundation::algebra::lattices::AffinityMask;

// The error of a call of <pthread.h> that did not give 0.
[[nodiscard]] ::foundation::os::Errno error_of(int code) noexcept { return ::foundation::os::error_of_code(code); }

// The key of the futex call of a start gate.
[[nodiscard]] ::fixy::futex::FutexKey gate_futex_key() noexcept {
    return ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex, start_syscall_atoms>();
}

// The state of the start gate of a task (the errors of
// fixy/os/ThreadTasks.h).
[[nodiscard]] StartGate read_start_gate(thread_task const& task) noexcept { return task.start_gate.load_acquire(); }

// Opens or closes the start gate of a task, and wakes its thread when the
// thread sleeps on the word of the gate (the wait at a start gate).
void write_start_gate(thread_task& task, StartGate gate) noexcept {
    if (task.start_gate.exchange_acq_rel(gate) != StartGate::parked) return;
    static_cast<void>(
        ::fixy::futex::detail::wake_waiters(gate_futex_key(), task.start_gate, ::fixy::futex::detail::kAllWaiters)
            .expect("the kernel wakes the thread that sleeps at its start gate"));
}

// The state of the start gate of a task once the door has opened or closed
// it (the wait at a start gate of fixy/os/ThreadTasks.h).  The door opens or
// closes each gate when the last start of the call returns.  The thread
// first spins for kShortSpin on the engine of foundation/os/WaitEngine.h: about
// one wake cost, or less when the engine reads the sign of a lost core.  A
// start can take much longer, such as under
// ThreadSanitizer or on a loaded host, while each early thread of a call of
// many threads waits for the last start.  A spin for that whole time burns
// the CPU that the door needs to start the rest.  So the thread then moves
// the gate from wait to parked and sleeps on its word until the door writes
// run or cancel, and the door wakes it.  A wake, a changed word and a handler
// of a signal each lead to a read of the gate again.
[[nodiscard]] StartGate wait_at_start_gate(thread_task& task) noexcept {
    // The two bodies capture the word of the gate and not the task, which holds an
    // erased body (StoresNoBorrowOutside of foundation/core/CaptureStore.h).
    auto const is_decided = [&word = task.start_gate]() noexcept {
        StartGate const gate = word.load_acquire();
        return gate != StartGate::wait && gate != StartGate::parked;
    };
    auto const park = [&word = task.start_gate]() noexcept {
        static_cast<void>(word.try_move_acq_rel(StartGate::wait, StartGate::parked));
        ::fixy::futex::detail::wait_on(gate_futex_key(), word, StartGate::parked, ::foundation::core::none)
            .match([](::fixy::futex::WaitEnd) noexcept {},
                   [](::foundation::os::Errno error) noexcept {
                       ::foundation::core::fatal("a new thread cannot sleep at its start gate: the futex wait failed "
                                                 "with the error {}",
                                                 static_cast<int>(error));
                   });
        return ::foundation::os::ParkOutcome::woke;
    };
    static_cast<void>(::foundation::os::WaitEngine::spin_then_park(
        ::foundation::os::detail::process_wait_facts.read_stated_budget(::foundation::os::kShortSpin), is_decided,
        park));
    return read_start_gate(task);
}

// Closes the start gate of each started task and joins its thread, after a
// later start of the call failed.  Each such thread ends with no task.
// Complexity: one store and one join for each started task.
void cancel_started_tasks(::foundation::core::View<thread_task> started, ::foundation::core::Alloc alloc) noexcept {
    for (thread_task& task : started) {
        write_start_gate(task, StartGate::cancel);
    }
    join_thread_tasks(started, alloc);
}

// Gives the calling thread the least timer slack (the timer slack of
// fixy/os/ThreadTasks.h).  The kernel gives no error for this option.
void take_least_timer_slack() noexcept {
    ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::prctl> const key =
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::prctl, start_syscall_atoms>();
    static_cast<void>(::foundation::os::raw_syscall(::fixy::granted_call(key), ::foundation::os::kPrctlSetTimerSlack,
                                                    ::foundation::os::kLeastTimerSlackNanos));
}

// True when the door gives the thread of the task a mask of its own.
[[nodiscard]] bool has_place(thread_task const& task) noexcept {
    return task.place != nullptr && !task.place->cpus.is_empty();
}

// The mask of the calling thread, or the empty mask when the kernel does not give it.
[[nodiscard]] AffinityMask read_own_mask() noexcept {
    return ::fixy::detail::sched_getaffinity_sys(
               ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_getaffinity, start_syscall_atoms>())
        .value_or(AffinityMask{});
}

// Sets the mask of the calling thread.  False when the kernel refuses it, and the thread
// then keeps its mask.
bool try_set_own_mask(AffinityMask const& cpus) noexcept {
    return ::fixy::detail::sched_setaffinity_sys(
               ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_setaffinity, start_syscall_atoms>(), cpus)
        .is_ok();
}

// The mask of the starter during the starts of one call (the threads that talk of
// fixy/os/ThreadTasks.h).  A new thread takes the mask of its starter, so the starter
// takes the CPUs of the next thread before the start.  The kernel then starts the thread
// on one of them.  A mask in the attributes of the thread costs more, because the C
// library sets it when the thread already began on another CPU.  The end of the object
// gives the starter its own mask back.
class StarterMask final {
public:
    // Options with a mask give each thread its CPUs, and the starter then keeps its mask.
    explicit StarterMask(ThreadOptions const& options) noexcept : is_unused_{!options.affinity.is_empty()} {}
    StarterMask(StarterMask const&) = delete("the starter gets its mask back one time");
    StarterMask& operator=(StarterMask const&) = delete("the starter gets its mask back one time");

    // A mask of each CPU follows the cpuset of the process, as the mask of a thread that
    // never set one does.  A starter with fewer CPUs than the cpuset gets the exact mask.
    ~StarterMask() {
        if (now_ == before_) return;
        static_cast<void>(try_set_own_mask(AffinityLattice::top()));
        if (!(read_own_mask() == before_)) static_cast<void>(try_set_own_mask(before_));
    }

    // Takes the CPUs of the next thread: the ones of its place, else the ones from which
    // the starter starts its threads.  A refused mask leaves the thread on the CPUs that
    // the starter has.
    void take_cpus_of(thread_task const& task) noexcept {
        if (is_unused_ || (own_place == nullptr && !has_place(task) && now_ == before_)) return;
        if (before_.is_empty()) {
            before_ = read_own_mask();
            now_ = before_;
        }
        AffinityMask const without_place = own_place == nullptr ? before_ : widen_to_starter(before_, *own_place);
        AffinityMask const& next = has_place(task) ? task.place->cpus : without_place;
        if (!(next == now_) && try_set_own_mask(next)) now_ = next;
    }

private:
    AffinityMask before_{};
    AffinityMask now_{};
    bool is_unused_ = false;
};

// The task of a new thread.  The thread sets its alternate signal stack in the
// memory that the starter mapped (the alternate stack of fixy/os/ThreadTasks.h), and it
// takes its timer slack before it waits at its start gate, so the call adds
// nothing to the time from the open gate to the task.  It ends with no task when
// the door closes the gate.  When the door opens it, the thread takes its name,
// so its task reads the name of the call, and it runs the task.  The thread
// holds the duty to end its heap for the time of its task (the life of a heap of
// foundation/alloc/Root.h), and the end of the duty detaches the heap, as the
// last act of the task.  The stack object ends after the task, and it puts back
// the alternate stack that the thread had before.
void run_task_on_thread(thread_task& task) noexcept {
    [[maybe_unused]] ::fixy::signal::ThreadSignalStack const signal_stack = task.signal_stack.match(
        [](::foundation::os::GuardedRegion const& memory) noexcept {
            return ::fixy::signal::ThreadSignalStack::install_on_calling_thread(memory);
        },
        []() noexcept -> ::fixy::signal::ThreadSignalStack {
            ::foundation::core::fatal("a thread of the thread door runs with no memory for its alternate stack");
        });
    take_least_timer_slack();
    if (wait_at_start_gate(task) == StartGate::cancel) return;
    if (task.name != nullptr && task.name->is_named()) {
        name_calling_thread(*task.name);
    }
    if (has_place(task)) own_place = task.place;
    ::foundation::alloc::ThreadHeapDuty heap_duty = ::foundation::alloc::begin_thread_heap();
    task.work();
    static_cast<::foundation::alloc::ThreadHeapDuty&&>(heap_duty).end();
    own_place = nullptr;
}

// The function of each new thread.  The task runs, and two last acts follow (the
// end of a thread of fixy/os/ThreadTasks.h).  The first one runs the hooks of the
// base that the C library refused.  The second one turns the cancellation of the
// thread off, so no late cancel takes the hooks of the base from the thread.
void* start_task(void* argument) noexcept {
    run_task_on_thread(*static_cast<thread_task*>(argument));
    ::foundation::os::run_refused_hooks_now();
    turn_cancellation_off();
    return nullptr;
}

// The start policy of the threads of one call, from the policy of the calling
// thread (the scheduling policy of fixy/os/ThreadTasks.h), or the error of
// the read.  The read asks the kernel, so a policy that a door of
// fixy/os/Sched.h set with a raw call reads as it is.
[[nodiscard]] ::foundation::core::Result<StartPolicy, ::foundation::os::Errno> read_start_policy() noexcept {
    return ::fixy::sched::detail::sched_getattr_sys(
               ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_getattr, start_syscall_atoms>())
        .map([](::foundation::os::KernelSchedAttr attributes) noexcept { return start_policy_of(attributes.policy); });
}

// Maps the memory of the alternate stack of the thread of a task.  Gives 0, or the
// number of the error of the kernel.  Complexity: two system calls.
[[nodiscard]] int map_signal_stack_of(thread_task& task) noexcept {
    ::foundation::core::Result<::foundation::os::GuardedRegion, ::foundation::os::Errno> mapped =
        ::fixy::signal::map_signal_stack();
    if (mapped.is_err()) [[unlikely]] {
        return static_cast<int>(static_cast<decltype(mapped)&&>(mapped).err().expect("the test above found an error"));
    }
    task.signal_stack.fill(static_cast<decltype(mapped)&&>(mapped).expect("the test above found a region"));
    return 0;
}

// Unmaps the memory of the alternate stack of a task whose thread ended or did not
// start.  Complexity: one system call.
void unmap_signal_stack_of(thread_task& task) noexcept { static_cast<void>(task.signal_stack.take()); }

// Starts the thread of the task at its position, with the memory of its alternate
// stack.  Gives 0, or the number of the error, and the task then holds no memory.
[[nodiscard]] int start_thread_of(StartAttributes& attributes, ThreadOptions const& options, thread_task& task,
                                  TaskPosition position) noexcept {
    std::uint64_t handle = 0;
    int code = map_signal_stack_of(task);
    if (code == 0) code = place_task(attributes, options, position);
    if (code == 0) code = start_thread(attributes, handle, &start_task, &task);
    task.handle = handle;
    if (code != 0) [[unlikely]] {
        unmap_signal_stack_of(task);
    }
    return code;
}

}  // namespace

// The one door of this file to the key of the raw start and the raw join
// (fixy/os/RawThread.h).  The home row of utils/rule-table.txt names this file
// as its one home.  No object of the class exists.
class ThreadDoorKey final : ::foundation::NoObject<ThreadDoorKey> {
public:
    [[nodiscard]] static constexpr RawThreadKey make() noexcept { return RawThreadKey{}; }
};

// prctl(PR_SET_NAME) names the calling thread, as pthread_setname_np of the
// C library does for its own thread.  The kernel copies at most 15
// characters and a zero, and ThreadName holds at most that.  In a build with
// a sanitizer, the primitive gives the call to the interceptor of prctl, so
// the reports of the sanitizer name the thread (the sanitizers of
// foundation/os/Syscall.h).
void name_calling_thread(ThreadName const& name) noexcept {
    ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::prctl> const key =
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::prctl, start_syscall_atoms>();
    static_cast<void>(::foundation::os::raw_syscall(::fixy::granted_call(key), ::foundation::os::kPrctlSetName,
                                                    static_cast<void const*>(name.c_str())));
}

AffinityMask read_starter_cpus() noexcept {
    AffinityMask const now = read_own_mask();
    return own_place == nullptr ? now : widen_to_starter(now, *own_place);
}

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
start_thread_tasks(::foundation::core::View<thread_task> tasks, ThreadOptions const& options,
                   ::foundation::core::Alloc alloc) noexcept {
    if (options.guard_bytes == 0) return ::foundation::core::err(::foundation::os::Errno::einval);
    CRUCIBLE_TRY(policy, read_start_policy());
    auto start_each = [tasks, &options, alloc](StartAttributes& attributes) noexcept -> int {
        StarterMask starter_mask{options};
        std::size_t started = 0;
        for (thread_task& task : tasks) {
            // A task with a name of its own keeps it, such as a stage of a
            // pipeline, and each other task takes the name of the options.
            if (task.name == nullptr) task.name = &options.name;
            task.start_gate.store_release(StartGate::wait);
            starter_mask.take_cpus_of(task);
            int const code = start_thread_of(attributes, options, task, TaskPosition{started});
            if (code != 0) [[unlikely]] {
                cancel_started_tasks(
                    tasks.window(0, started).expect("start_thread_tasks: the started tasks are a prefix of the tasks"),
                    alloc);
                return code;
            }
            ++started;
        }
        for (thread_task& task : tasks) {
            write_start_gate(task, StartGate::run);
        }
        return 0;
    };
    int const code = with_start_attributes(ThreadDoorKey::make(), options, policy, AttributesCall{start_each});
    if (code != 0) return ::foundation::core::err(error_of(code));
    return ::foundation::core::Unit{};
}

void join_thread_tasks(::foundation::core::View<thread_task> tasks, ::foundation::core::Alloc alloc) noexcept {
    for (thread_task& task : tasks) {
        join_thread_task(task, alloc);
    }
}

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
run_thread_tasks(::foundation::core::View<thread_task> tasks, ThreadOptions const& options,
                 ::foundation::core::Alloc alloc) noexcept {
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> started =
        start_thread_tasks(tasks, options, alloc);
    if (started.is_err()) return started;
    join_thread_tasks(tasks, alloc);
    return ::foundation::core::Unit{};
}

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
start_thread_task(thread_task& task, ThreadOptions const& options) noexcept {
    if (options.guard_bytes == 0) return ::foundation::core::err(::foundation::os::Errno::einval);
    CRUCIBLE_TRY(policy, read_start_policy());
    auto start_one = [&task, &options](StartAttributes& attributes) noexcept -> int {
        // One thread has no peer that can fail to start, so its gate is open.
        task.start_gate.store_release(StartGate::run);
        StarterMask starter_mask{options};
        starter_mask.take_cpus_of(task);
        return start_thread_of(attributes, options, task, TaskPosition{0});
    };
    int const code = with_start_attributes(ThreadDoorKey::make(), options, policy, AttributesCall{start_one});
    if (code != 0) return ::foundation::core::err(error_of(code));
    return ::foundation::core::Unit{};
}

// The join (the end of a thread of fixy/os/ThreadTasks.h).  The joiner posts the
// open envelopes of its heap, so no remote free waits in its outbox while it
// sleeps (foundation/alloc/Outbox.h).  Then it sleeps in the join of the C library
// until the kernel clears the thread id of the thread.  The sleep has no limit,
// because a body and a destructor of a thread key can take any time.  The join of
// the C library orders each write of the thread before its return.  An error of
// the join ends the process with the name of the thread.
void join_thread_task(thread_task& task, ::foundation::core::Alloc alloc) noexcept {
    ::foundation::alloc::OutboxFlushed const flushed = ::foundation::alloc::flush_thread_outbox(alloc);
    static_cast<void>(flushed);
    int const code = join_thread(ThreadDoorKey::make(), task.handle);
    if (code == 0) {
        // The thread ended, so no signal runs on its alternate stack.
        unmap_signal_stack_of(task);
        return;
    }
    ::foundation::core::TextView const name =
        task.name == nullptr || !task.name->is_named()
            ? ::foundation::core::TextView{"(no name)"}
            : ::foundation::core::mint_foreign_text(task.name->c_str(),
                                                    ::foundation::core::ElementCount{task.name->visible_length()})
                  .characters();
    ::foundation::core::fatal("the join of the thread {} of the thread door failed with the error {} of pthread_join",
                              name, code);
}

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
run_in_fork_child_(void (*hook)() noexcept) noexcept {
    return ::foundation::os::register_fork_hooks(
        ::foundation::os::ForkHooks{.prepare = nullptr, .parent = nullptr, .child = hook});
}

}  // namespace fixy::thread::detail

// The bodies of the report of a started thread (fixy/os/StartReport.h).
namespace fixy::thread {

void StartReport::rearm() const noexcept {
    error_.store_release(::foundation::os::Errno::ecanceled);
    word_.store_release(Word::silent);
}

bool StartReport::keep_(::fixy::futex::FutexKey key) const noexcept {
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> const kept =
        ::foundation::os::run_last_at_thread_exit(end_);
    for (::foundation::os::Errno const error : kept.err())
        tell_(key, Word::refused, error);
    return kept.is_ok();
}

// Only the started thread tells, so no word comes between the test and the store.
void StartReport::tell_(::fixy::futex::FutexKey key, Word word, ::foundation::os::Errno error) const noexcept {
    Word const seen = word_.load_acquire();
    if (seen != Word::silent && seen != Word::awaited) return;
    error_.store_release(error);
    if (word_.exchange_acq_rel(word) != Word::awaited) return;
    static_cast<void>(::fixy::futex::detail::wake_waiters(key, word_, ::fixy::futex::detail::kAllWaiters)
                          .expect("the kernel wakes the starter that sleeps at the report of its thread"));
}

void StartReport::wait_(::fixy::futex::FutexKey key) const noexcept {
    // The two bodies capture the word and not the report, which holds an erased
    // call (StoresNoBorrowOutside of foundation/core/CaptureStore.h).
    auto const is_told = [&word = word_]() noexcept {
        Word const seen = word.load_acquire();
        return seen == Word::started || seen == Word::refused;
    };
    auto const park = [&word = word_, key]() noexcept {
        static_cast<void>(word.try_move_acq_rel(Word::silent, Word::awaited));
        ::fixy::futex::detail::wait_on(key, word, Word::awaited, ::foundation::core::none)
            .match([](::fixy::futex::WaitEnd) noexcept {},
                   [](::foundation::os::Errno error) noexcept {
                       ::foundation::core::fatal("a starter cannot sleep at the report of its thread: the futex wait "
                                                 "failed with the error {}",
                                                 static_cast<int>(error));
                   });
        return ::foundation::os::ParkOutcome::woke;
    };
    static_cast<void>(::foundation::os::WaitEngine::spin_then_park(
        ::foundation::os::detail::process_wait_facts.read_budget(), is_told, park));
}

void StartReport::tell_the_end_(StartReport& report) noexcept {
    report.tell_(detail::gate_futex_key(), Word::refused, ::foundation::os::Errno::ecanceled);
}

}  // namespace fixy::thread
