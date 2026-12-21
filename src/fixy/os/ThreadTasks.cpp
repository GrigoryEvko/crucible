// The door of fixy/os/ThreadTasks.h: the one owner of <pthread.h>.  POSIX
// makes <pthread.h> give the symbols of <sched.h>, so the set of CPUs needs
// no include of its own.  A call of <pthread.h> gives its error number as
// its result, and the asm-generic numbers of foundation::os::Errno are the
// numbers of the C library on x86_64 and aarch64.

#include <fixy/os/ThreadTasks.h>

#include <fixy/atoms/Syscall.h>
#include <fixy/os/Futex.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Signal.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/alloc/Root.h>
#include <foundation/core/Id.h>
#include <foundation/core/Report.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/PrctlWords.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/Syscall.h>
#include <foundation/os/ThreadExit.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>
#include <foundation/reflect/TypeList.h>

#include <pthread.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::thread::detail {

// The calls that the door issues with no context: the read of the policy of
// the starter at each start, the wait and the wake of a start gate (the wait
// at a start gate of fixy/os/ThreadTasks.h), the yield of the wait for the
// tail of a thread (the end of a thread), and the name of a thread at its
// start.  The keys come from this grant set.
using start_syscall_atoms =
    ::foundation::reflect::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getattr>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::futex>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_yield>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::prctl>>;

}  // namespace fixy::thread::detail

// The alias is the grant set of this file (the grant sets of
// fixy/os/GrantKey.h).
template <>
struct fixy::GrantSet<fixy::thread::detail::start_syscall_atoms> final {
    static constexpr bool is_stated = true;
};

namespace fixy::thread::detail {

namespace {

// Set of CPUs: a set of CPUs of the C library is an array of words of 64
// bits, with the bit of CPU N in the word N / 64 at the place N % 64, on
// x86_64 and aarch64.  An affinity mask has the same layout and the same
// size, so the bytes of the mask are the bytes of the set.
static_assert(::foundation::algebra::lattices::AffinityMask::kBits == CPU_SETSIZE,
              "an affinity mask must hold each CPU that a set of CPUs of the C library can name, and no more");
static_assert(sizeof(::foundation::algebra::lattices::AffinityMask) == sizeof(::cpu_set_t),
              "an affinity mask must have the bytes of a set of CPUs of the C library, and no more");
static_assert(std::is_trivially_copyable_v<::foundation::algebra::lattices::AffinityMask>
                  && std::is_trivially_copyable_v<::cpu_set_t>,
              "the door copies the bytes of an affinity mask into a set of CPUs");

// The error of a call of <pthread.h> that did not give 0.
[[nodiscard]] ::foundation::os::Errno error_of(int code) noexcept { return ::foundation::os::error_of_code(code); }

// The set of CPUs of the C library that holds each CPU of the mask (the set
// of CPUs).
void fill_cpu_set(::foundation::algebra::lattices::AffinityMask const& mask, ::cpu_set_t& set) noexcept {
    __builtin_memcpy(&set, &mask, sizeof(set));
}

struct TaskPositionTag final {};

// The position of a task in the list of one call, from 0.
using TaskPosition = ::foundation::core::Id<TaskPositionTag, std::uint64_t>;

// The set of the one CPU of the task at a position under OneCpuEach: the CPU
// at that position in the ascending CPUs of the mask, modulo their count.  An
// empty mask gives the empty set.  The walk reads the set of the C library
// with its macros, so it runs no contract check of the mask.  Complexity:
// linear in the CPUs of a set.
[[nodiscard]] ::cpu_set_t cpu_set_of_task(::foundation::algebra::lattices::AffinityMask const& mask,
                                          TaskPosition position) noexcept {
    ::cpu_set_t one{};
    std::uint64_t const count = mask.popcount();
    if (count == 0) return one;
    ::cpu_set_t all{};
    fill_cpu_set(mask, all);
    std::uint64_t remaining = position.raw() % count;
    for (std::size_t cpu = 0; cpu < std::size_t{CPU_SETSIZE}; ++cpu) {
        if (!CPU_ISSET(cpu, &all)) continue;
        if (remaining == 0) {
            CPU_SET(cpu, &one);
            return one;
        }
        --remaining;
    }
    return one;
}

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
// first spins by the wait budget of the process on the engine of
// foundation/os/WaitEngine.h: one wake cost, or less when the engine reads
// the sign of a lost core.  A start can take much longer, such as under
// ThreadSanitizer or on a loaded host, while each early thread of a call of
// many threads waits for the last start.  A spin for that whole time burns
// the CPU that the door needs to start the rest.  So the thread then moves
// the gate from wait to parked and sleeps on its word until the door writes
// run or cancel, and the door wakes it.  A wake, a changed word and a handler
// of a signal each lead to a read of the gate again.
[[nodiscard]] StartGate wait_at_start_gate(thread_task& task) noexcept {
    auto const is_decided = [&task]() noexcept {
        StartGate const gate = read_start_gate(task);
        return gate != StartGate::wait && gate != StartGate::parked;
    };
    auto const park = [&task]() noexcept {
        static_cast<void>(task.start_gate.try_move_acq_rel(StartGate::wait, StartGate::parked));
        ::fixy::futex::detail::wait_on(gate_futex_key(), task.start_gate, StartGate::parked, ::foundation::core::none)
            .match([](::fixy::futex::WaitEnd) noexcept {},
                   [](::foundation::os::Errno error) noexcept {
                       ::foundation::core::fatal("a new thread cannot sleep at its start gate: the futex wait failed "
                                                 "with the error {}",
                                                 static_cast<int>(error));
                   });
        return ::foundation::os::ParkOutcome::woke;
    };
    static_cast<void>(::foundation::os::WaitEngine::spin_then_park(
        ::foundation::os::detail::process_wait_facts.read_budget(), is_decided, park));
    return read_start_gate(task);
}

// Closes the start gate of each started task and joins its thread, after a
// later start of the call failed.  Each such thread ends with no task.
// Complexity: one store and one join for each started task.
void cancel_started_tasks(::foundation::core::View<thread_task> started) noexcept {
    for (thread_task& task : started) {
        write_start_gate(task, StartGate::cancel);
    }
    for (thread_task& task : started) {
        join_thread_task(task);
    }
}

// The hook of the end of a thread of the door: it writes exited into the end
// word of its task, and wakes the joiner when the joiner sleeps on the word
// (the end of a thread of fixy/os/ThreadTasks.h).  The thread registers the
// hook first, so the C library runs it after each later hook of the end of
// the thread and each destructor of its thread storage of C++.  The joiner
// can free the frame of the task as soon as it reads exited, and the record
// of the hook lives in that task.  So the hook takes the address of the word
// before the exchange, and no code after the exchange reads a field of the
// task: the wake takes only the address, and the kernel reads no memory
// there (the wake at an address of fixy/os/Futex.h).
void write_end_word(::foundation::core::ErasedAddress argument) noexcept {
    ::fixy::futex::StateWord<EndState>& word =
        ::foundation::core::detail::restore_erased_<::fixy::futex::StateWord<EndState>>(argument);
    ::fixy::futex::WordAddress const address = ::fixy::futex::address_of_word(word);
    if (word.exchange_acq_rel(EndState::exited) != EndState::parked) return;
    static_cast<void>(::fixy::futex::detail::wake_at(gate_futex_key(), address, 1)
                          .expect("the kernel wakes the thread that joins at the end word"));
}

// Writes the record of the hook of the end of the thread into the task, with
// the end word as its object, and registers the record before any other hook
// of the thread (the end of a thread).  The task lives until the join, so the
// record lives until the hook begins (the record of
// foundation/os/ThreadExit.h).  A refused registration ends the process,
// because the joiner would wait for good.
void register_end_of_thread(thread_task& task) noexcept {
    task.end_record =
        ::foundation::os::ThreadExitRecord{&write_end_word, ::foundation::core::mint_erased_address(task.end_word)};
    ::foundation::os::run_at_thread_exit(task.end_record)
        .match([](::foundation::core::Unit) noexcept {},
               [](::foundation::os::Errno error) noexcept {
                   ::foundation::core::fatal("a thread of the thread door cannot register the end of the thread: the "
                                             "C library refused the hook with the error {}, and the join would wait "
                                             "for good",
                                             static_cast<int>(error));
               });
}

// The task of a new thread.  The thread sets its alternate signal stack, and
// it takes its name, so its task reads the name of the call.  It runs its
// task when the door opens its start gate, and it ends with no task when the
// door closes the gate.  The thread holds the duty to end its heap for the
// time of its task (the life of a heap of foundation/alloc/Root.h), and the
// end of the duty detaches the heap, as the last act of the task.  The stack
// object ends after the task, and it puts back the alternate stack that the
// thread had before (the alternate stack of fixy/os/ThreadTasks.h).
void run_task_on_thread(thread_task& task) noexcept {
    [[maybe_unused]] ::fixy::signal::ThreadSignalStack const signal_stack =
        ::fixy::signal::ThreadSignalStack::install_on_calling_thread();
    if (wait_at_start_gate(task) == StartGate::cancel) return;
    if (task.name != nullptr && task.name->is_named()) {
        name_calling_thread(*task.name);
    }
    ::foundation::alloc::ThreadHeapDuty heap_duty = ::foundation::alloc::begin_thread_heap();
    task.run(task.frame);
    static_cast<::foundation::alloc::ThreadHeapDuty&&>(heap_duty).end();
}

// The function of each new thread.  The thread first registers the hook that
// writes its end word, so the C library runs that hook last at the end of
// the thread (the end of a thread of fixy/os/ThreadTasks.h).  The task then
// runs, and the function returns.
void* start_task(void* argument) noexcept {
    thread_task& task = *static_cast<thread_task*>(argument);
    register_end_of_thread(task);
    run_task_on_thread(task);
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

// The attributes of each thread of one call, or the code of the call that
// refused an option.  The destructor ends the attributes in each case.  Each
// thread starts joinable, the default of the attributes, and the join frees
// its stack and its record (the end of a thread of fixy/os/ThreadTasks.h).
// An ordinary start policy sets SCHED_OTHER and the priority 0 in the
// attributes.  The C library takes the policy and the priority of the starter
// unless the attributes set both.
class StartAttributes {
public:
    StartAttributes(ThreadOptions const& options, StartPolicy policy) noexcept {
        code_ = ::pthread_attr_init(&attributes_);
        if (code_ != 0) return;
        is_initialized_ = true;
        code_ = ::pthread_attr_setstacksize(&attributes_, options.stack_bytes);
        if (code_ == 0) code_ = ::pthread_attr_setguardsize(&attributes_, options.guard_bytes);
        if (code_ == 0 && options.affinity != ::foundation::algebra::lattices::AffinityMask{}) {
            ::cpu_set_t set{};
            fill_cpu_set(options.affinity, set);
            code_ = ::pthread_attr_setaffinity_np(&attributes_, sizeof(set), &set);
        }
        if (code_ == 0 && policy == StartPolicy::ordinary) {
            ::sched_param const ordinary{};
            code_ = ::pthread_attr_setinheritsched(&attributes_, PTHREAD_EXPLICIT_SCHED);
            if (code_ == 0) code_ = ::pthread_attr_setschedpolicy(&attributes_, SCHED_OTHER);
            if (code_ == 0) code_ = ::pthread_attr_setschedparam(&attributes_, &ordinary);
        }
    }

    StartAttributes(StartAttributes const&) = delete("the attributes of one call end one time");
    StartAttributes& operator=(StartAttributes const&) = delete("the attributes of one call end one time");

    ~StartAttributes() {
        if (is_initialized_) static_cast<void>(::pthread_attr_destroy(&attributes_));
    }

    [[nodiscard]] int code() const noexcept { return code_; }
    [[nodiscard]] ::pthread_attr_t const* attributes() const noexcept { return &attributes_; }

    // Gives the next thread of the call the CPU of its task under
    // OneCpuEach, and gives the code of the C library.  The attributes keep
    // the mask of the options under SharedMask, and for an empty mask.
    [[nodiscard]] int place_task(ThreadOptions const& options, TaskPosition position) noexcept {
        if (options.placement != ThreadPlacement::OneCpuEach) return 0;
        if (options.affinity == ::foundation::algebra::lattices::AffinityMask{}) return 0;
        ::cpu_set_t const one = cpu_set_of_task(options.affinity, position);
        return ::pthread_attr_setaffinity_np(&attributes_, sizeof(one), &one);
    }

private:
    ::pthread_attr_t attributes_{};
    int code_ = 0;
    bool is_initialized_ = false;
};

}  // namespace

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

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
start_thread_tasks(::foundation::core::View<thread_task> tasks, ThreadOptions const& options) noexcept {
    if (options.guard_bytes == 0) return ::foundation::core::err(::foundation::os::Errno::einval);
    CRUCIBLE_TRY(policy, read_start_policy());
    StartAttributes attributes{options, policy};
    if (attributes.code() != 0) return ::foundation::core::err(error_of(attributes.code()));
    std::size_t started = 0;
    for (thread_task& task : tasks) {
        // A task with a name of its own keeps it, such as a stage of a
        // pipeline, and each other task takes the name of the options.
        if (task.name == nullptr) task.name = &options.name;
        task.start_gate.store_release(StartGate::wait);
        task.end_word.store_release(EndState::running);
        ::pthread_t handle{};
        int code = attributes.place_task(options, TaskPosition{started});
        if (code == 0) code = ::pthread_create(&handle, attributes.attributes(), &start_task, &task);
        task.handle = handle;
        if (code != 0) [[unlikely]] {
            cancel_started_tasks(
                tasks.window(0, started).expect("start_thread_tasks: the started tasks are a prefix of the tasks"));
            return ::foundation::core::err(error_of(code));
        }
        ++started;
    }
    for (thread_task& task : tasks) {
        write_start_gate(task, StartGate::run);
    }
    return ::foundation::core::Unit{};
}

void join_thread_tasks(::foundation::core::View<thread_task> tasks) noexcept {
    for (thread_task& task : tasks) {
        join_thread_task(task);
    }
}

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
run_thread_tasks(::foundation::core::View<thread_task> tasks, ThreadOptions const& options) noexcept {
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> started =
        start_thread_tasks(tasks, options);
    if (started.is_err()) return started;
    join_thread_tasks(tasks);
    return ::foundation::core::Unit{};
}

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
start_thread_task(thread_task& task, ThreadOptions const& options) noexcept {
    if (options.guard_bytes == 0) return ::foundation::core::err(::foundation::os::Errno::einval);
    CRUCIBLE_TRY(policy, read_start_policy());
    StartAttributes attributes{options, policy};
    if (attributes.code() != 0) return ::foundation::core::err(error_of(attributes.code()));
    // One thread has no peer that can fail to start, so its gate is open.
    task.start_gate.store_release(StartGate::run);
    task.end_word.store_release(EndState::running);
    ::pthread_t handle{};
    int code = attributes.place_task(options, TaskPosition{0});
    if (code == 0) code = ::pthread_create(&handle, attributes.attributes(), &start_task, &task);
    task.handle = handle;
    if (code != 0) return ::foundation::core::err(error_of(code));
    return ::foundation::core::Unit{};
}

namespace {

// The handle of a task holds a pthread_t.
static_assert(sizeof(::pthread_t) == sizeof(std::uint64_t), "the handle of a task holds the pthread_t of its thread");

// The most yields of the wait for the tail of one thread (the end of a
// thread of fixy/os/ThreadTasks.h).  A yield is a system call of 100 ns or
// more, so the bound is 6 s or more of yields, and a tail takes some
// microseconds.
constexpr std::uint64_t kTailYields = std::uint64_t{1} << 26U;

// The wait for the tail of the thread of task, after its end word: the
// joiner spins by the wait budget of the process on pthread_tryjoin_np, which
// never blocks, and then yields the CPU between two tries, so a tail on the
// CPU of the joiner runs.  The call gives 0 after the kernel cleared the
// thread id of the thread, and it frees the thread then.  EBUSY tells that
// the tail runs.  Each other code, and a tail past kTailYields yields, end
// the process with the name of the thread.
void wait_for_tail(thread_task& task) noexcept {
    ::pthread_t const handle = task.handle;
    ::foundation::core::TextView const name =
        task.name == nullptr || !task.name->is_named()
            ? ::foundation::core::TextView{"(no name)"}
            : ::foundation::core::mint_foreign_text(task.name->c_str(),
                                                    ::foundation::core::ElementCount{task.name->visible_length()})
                  .characters();
    bool is_joined = false;
    auto const has_exited = [handle, name, &is_joined]() noexcept {
        if (is_joined) return true;
        int const code = ::pthread_tryjoin_np(handle, nullptr);
        if (code == 0) {
            is_joined = true;
            return true;
        }
        if (error_of(code) != ::foundation::os::Errno::ebusy) [[unlikely]] {
            ::foundation::core::fatal("the join of the thread {} of the thread door failed with the error {} of "
                                      "pthread_tryjoin_np after its end word",
                                      name, code);
        }
        return false;
    };
    std::uint64_t yields = 0;
    auto const yield = [&yields, name]() noexcept {
        if (++yields > kTailYields) [[unlikely]] {
            ::foundation::core::fatal("the thread {} of the thread door wrote its end word, but the kernel did not end "
                                      "the thread after {} yields of its joiner",
                                      name, kTailYields);
        }
        ::fixy::sched::detail::sched_yield_sys(
            ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_yield, start_syscall_atoms>());
        return ::foundation::os::ParkOutcome::woke;
    };
    static_cast<void>(::foundation::os::WaitEngine::spin_then_park(
        ::foundation::os::detail::process_wait_facts.read_budget(), has_exited, yield));
}

}  // namespace

// The wait of the join (the end of a thread of fixy/os/ThreadTasks.h).  The
// joiner first spins by the wait budget of the process on the engine of
// foundation/os/WaitEngine.h, so a body that ends at once costs no call of
// the kernel.  Then it moves the end word from running to parked and sleeps
// on it until the hook of the end of the thread writes exited and wakes it.
// A wake, a changed word and a handler of a signal each lead to a read of
// the word again.  The acquire read of exited orders each write of the
// thread before the end of the join.  The join then waits for the tail of the
// thread (wait_for_tail).
void join_thread_task(thread_task& task) noexcept {
    auto const has_ended = [&task]() noexcept { return task.end_word.load_acquire() == EndState::exited; };
    auto const park = [&task]() noexcept {
        static_cast<void>(task.end_word.try_move_acq_rel(EndState::running, EndState::parked));
        ::fixy::futex::detail::wait_on(gate_futex_key(), task.end_word, EndState::parked, ::foundation::core::none)
            .match([](::fixy::futex::WaitEnd) noexcept {},
                   [](::foundation::os::Errno error) noexcept {
                       ::foundation::core::fatal("the join of a thread of the thread door cannot sleep on its end "
                                                 "word: the futex wait failed with the error {}",
                                                 static_cast<int>(error));
                   });
        return ::foundation::os::ParkOutcome::woke;
    };
    static_cast<void>(::foundation::os::WaitEngine::spin_then_park(
        ::foundation::os::detail::process_wait_facts.read_budget(), has_ended, park));
    wait_for_tail(task);
}

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
run_in_fork_child_(void (*hook)() noexcept) noexcept {
    return ::foundation::os::register_fork_hooks(
        ::foundation::os::ForkHooks{.prepare = nullptr, .parent = nullptr, .child = hook});
}

}  // namespace fixy::thread::detail
