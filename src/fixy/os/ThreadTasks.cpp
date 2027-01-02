// The door of fixy/os/ThreadTasks.h.  The raw start and the raw join of a thread
// come from fixy/os/RawThread.h, whose source is the one owner of <pthread.h>.
// A call of <pthread.h> gives its error number as its result, and the
// asm-generic numbers of foundation::os::Errno are the numbers of the C library
// on x86_64 and aarch64.

#include <fixy/os/ThreadTasks.h>

#include <fixy/atoms/Syscall.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/LocalMemoryPolicy.h>
#include <fixy/os/MemoryHelper.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/RawThread.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Signal.h>
#include <fixy/os/StartReport.h>
#include <fixy/os/StarterCpus.h>
#include <fixy/os/StarterMask.h>
#include <foundation/NoObject.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/Root.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Report.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/GuardedRegion.h>
#include <foundation/os/PrctlWords.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/SleeperWait.h>
#include <foundation/os/SleeperWord.h>
#include <foundation/os/Syscall.h>
#include <foundation/os/ThreadExit.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/reflect/TypeList.h>

#include <cstddef>
#include <cstdint>

namespace fixy::thread::detail {

// The calls that the door issues with no context: the read of the policy of
// the starter at each start, the read and the change of its mask for the threads
// that talk, the name and the timer slack of a thread at its start, and the read
// and the change of its memory policy (fixy/os/LocalMemoryPolicy.h).  The keys
// come from this grant set.
using start_syscall_atoms =
    ::foundation::reflect::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getattr>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getaffinity>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_setaffinity>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::prctl>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::get_mempolicy>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::set_mempolicy>>;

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

using ::foundation::algebra::lattices::AffinityMask;

// The error of a call of <pthread.h> that did not give 0.
[[nodiscard]] ::foundation::os::Errno error_of(int code) noexcept { return ::foundation::os::error_of_code(code); }

// The state of the start gate of a task once the door has opened or closed
// it (the wait at a start gate of fixy/os/ThreadTasks.h).  The door opens or
// closes each gate when the last start of the call returns.  The thread
// first spins for kShortSpin: about one wake cost, or less when the engine of
// the spin reads the sign of a lost core.  A start can take much longer, such as
// under ThreadSanitizer or on a loaded host, while each early thread of a call
// of many threads waits for the last start.  A spin for that whole time burns
// the CPU that the door needs to start the rest.  So the thread then sleeps on
// the word of the gate, and the door wakes it.
[[nodiscard]] StartGate wait_at_start_gate(thread_task& task) noexcept {
    ::foundation::os::wait_until_ended(task.start_gate, ::foundation::os::kShortSpin, []() noexcept {
        return ::foundation::os::KeepsOutbox{"a new thread has no heap before its gate opens"};
    });
    return task.start_gate.load_acquire();
}

// Closes the start gate of each started task and joins its thread, after a
// later start of the call failed.  Each such thread ends with no task.
// Complexity: one exchange and one join for each started task.
void cancel_started_tasks(::foundation::core::View<thread_task> started, ::foundation::core::Alloc alloc) noexcept {
    for (thread_task& task : started) {
        task.start_gate.change_to<StartGate::cancel>();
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

// The door of the calling thread to its mask (the door of fixy/os/StarterMask.h).
struct OwnMaskDoor final {
    [[nodiscard]] AffinityMask read() const noexcept {
        return ::fixy::detail::sched_getaffinity_sys(
                   ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_getaffinity, start_syscall_atoms>())
            .value_or(AffinityMask{});
    }

    [[nodiscard]] bool try_set(AffinityMask const& cpus) const noexcept {
        return ::fixy::detail::sched_setaffinity_sys(
                   ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_setaffinity, start_syscall_atoms>(),
                   cpus, ::fixy::detail::PinRecord::new_event)
            .is_ok();
    }
};

// The task of a new thread, which has its alternate signal stack.  The thread
// takes its timer slack and its own mask before it waits at its start gate, so the
// calls add nothing to the time from the open gate to the task.  It ends with no task when
// the door closes the gate.  When the door opens it, the thread takes its name,
// so its task reads the name of the call, and it runs the task.  The thread
// holds the duty to end its heap for the time of its task (the life of a heap of
// foundation/alloc/Root.h), and the end of the duty detaches the heap, as the
// last act of the task.
void run_task_with_signal_stack(thread_task& task) noexcept {
    take_least_timer_slack();
    if (!task.own_cpus.is_empty()) {
        OwnMaskDoor own_mask{};
        take_mask_back(own_mask, task.own_cpus);
    }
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

// The task of a new thread.  The thread sets its alternate signal stack in the
// memory that the starter mapped (the alternate stack of fixy/os/ThreadTasks.h), unless
// its start gave it one.  The stack object ends after the task, and it puts back
// the alternate stack that the thread had before.
void run_task_on_thread(thread_task& task) noexcept {
    if (gives_signal_stack()) return run_task_with_signal_stack(task);
    [[maybe_unused]] ::fixy::signal::ThreadSignalStack const signal_stack = task.signal_stack.match(
        [](::foundation::os::GuardedRegion const& memory) noexcept {
            return ::fixy::signal::ThreadSignalStack::install_on_calling_thread(memory);
        },
        []() noexcept -> ::fixy::signal::ThreadSignalStack {
            ::foundation::core::fatal("a thread of the thread door runs with no memory for its alternate stack");
        });
    run_task_with_signal_stack(task);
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
    int code = gives_signal_stack() ? 0 : map_signal_stack_of(task);
    if (code == 0) code = place_task(attributes, options, position);
    if (code == 0) {
        ::fixy::pages::detail::prepare_first_thread_();
        code = start_thread(attributes, handle, &start_task, &task);
    }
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

void name_calling_thread(ThreadName const& name) noexcept {
    name_calling_thread_sys(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::prctl, start_syscall_atoms>(),
                            name);
}

AffinityMask read_starter_cpus() noexcept { return widen_own_mask(OwnMaskDoor{}.read()); }

ThreadOptions options_of_thread(ThreadOptions const& options, std::uint32_t position) noexcept {
    std::uint16_t const count = options.affinity.popcount();
    if (options.placement != ThreadPlacement::OneCpuEach || count == 0) return options;
    ThreadOptions one = options;
    one.placement = ThreadPlacement::SharedMask;
    std::uint32_t left = position % count;
    for (::foundation::algebra::lattices::CpuIndex const cpu : options.affinity) {
        if (left == 0) {
            one.affinity = ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a mask has a mask");
            return one;
        }
        --left;
    }
    ::foundation::core::unreachable();
}

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
start_thread_tasks(::foundation::core::View<thread_task> tasks, ThreadOptions const& options,
                   ::foundation::core::Alloc alloc) noexcept {
    if (options.guard_bytes == 0) return ::foundation::core::err(::foundation::os::Errno::einval);
    CRUCIBLE_TRY(policy, read_start_policy());
    CRUCIBLE_TRY(armed, ::foundation::os::arm_fork_epoch());
    static_cast<void>(armed);
    auto start_each = [tasks, &options, alloc](StartAttributes& attributes) noexcept -> int {
        OwnMaskDoor own_mask{};
        StarterMask starter_mask{own_mask, own_place, read_begin_cpus(options)};
        std::size_t started = 0;
        for (thread_task& task : tasks) {
            // A task with a name of its own keeps it, such as a stage of a
            // pipeline, and each other task takes the name of the options.
            if (task.name == nullptr) task.name = &options.name;
            task.start_gate.restart(StartGate::wait);
            if (options.affinity.is_empty()) task.own_cpus = starter_mask.take_cpus_of(task.place);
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
            task.start_gate.change_to<StartGate::run>();
        }
        return 0;
    };
    int const code = with_start_attributes(ThreadDoorKey::make(), options, policy, AttributesCall{start_each});
    if (code != 0) return ::foundation::core::err(error_of(code));
    return ::foundation::core::Unit{};
}

namespace {

// The join (the end of a thread of fixy/os/ThreadTasks.h).  The joiner posts the
// open envelopes of its heap, so no remote free waits in its outbox while it
// sleeps (foundation/alloc/Outbox.h).  Then it sleeps in the join of the C library
// until the kernel clears the thread id of the thread.  The sleep has no limit,
// because a body and a destructor of a thread key can take any time.  The join of
// the C library orders each write of the thread before its return.  An error of
// the join ends the process with the name of the thread.
void join_one_thread(thread_task& task, ::foundation::core::Alloc alloc) noexcept {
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

}  // namespace

void join_thread_tasks(::foundation::core::View<thread_task> tasks, ::foundation::core::Alloc alloc) noexcept {
    for (thread_task& task : tasks) {
        join_one_thread(task, alloc);
    }
    end_joins();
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
    CRUCIBLE_TRY(armed, ::foundation::os::arm_fork_epoch());
    static_cast<void>(armed);
    auto start_one = [&task, &options](StartAttributes& attributes) noexcept -> int {
        // One thread has no peer that can fail to start, so its gate is open.
        task.start_gate.restart(StartGate::run);
        OwnMaskDoor own_mask{};
        StarterMask starter_mask{own_mask, own_place, read_begin_cpus(options)};
        if (options.affinity.is_empty()) task.own_cpus = starter_mask.take_cpus_of(task.place);
        return start_thread_of(attributes, options, task, TaskPosition{0});
    };
    int const code = with_start_attributes(ThreadDoorKey::make(), options, policy, AttributesCall{start_one});
    if (code != 0) return ::foundation::core::err(error_of(code));
    return ::foundation::core::Unit{};
}

void join_thread_task(thread_task& task, ::foundation::core::Alloc alloc) noexcept {
    join_one_thread(task, alloc);
    end_joins();
}

CallProcess::CallProcess() noexcept : epoch_{::foundation::os::current_fork_epoch()} {}

void CallProcess::expect_at_a_join(std::size_t threads) const noexcept {
    if (threads == 0 || ::foundation::os::current_fork_epoch() == epoch_) return;
    ::foundation::core::fatal("a child of a fork came to the join of a thread door.  The threads of the call run only "
                              "in the parent, so the child cannot wait for them.  End the child before the call "
                              "returns: start a program in the continuation, or call _exit there");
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
    word_.restart(Word::silent);
}

bool StartReport::keep_() const noexcept {
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> const kept =
        ::foundation::os::run_last_at_thread_exit(end_);
    for (::foundation::os::Errno const error : kept.err())
        tell_(Word::refused, error);
    return kept.is_ok();
}

// Only the started thread tells, so no word comes between the test and the change.
void StartReport::tell_(Word word, ::foundation::os::Errno error) const noexcept {
    if (word_.has_ended()) return;
    error_.store_release(error);
    CRUCIBLE_FATAL_INVARIANT(word_.try_take_over(Word::silent, word));
}

void StartReport::wait_(::foundation::core::Alloc alloc) const noexcept {
    ::foundation::os::wait_until_ended(word_, ::foundation::os::kShortSpin,
                                       [alloc]() noexcept { return ::foundation::alloc::flush_thread_outbox(alloc); });
}

void StartReport::tell_the_end_(StartReport& report) noexcept {
    report.tell_(Word::refused, ::foundation::os::Errno::ecanceled);
}

}  // namespace fixy::thread

// The bodies of the CPUs of a starter (fixy/os/StarterCpus.h).
namespace fixy::thread {

::foundation::algebra::lattices::AffinityMask
widen_own_mask(::foundation::algebra::lattices::AffinityMask const& now) noexcept {
    return detail::own_place == nullptr ? now : widen_to_starter(now, *detail::own_place);
}

WideMaskScope::WideMaskScope() noexcept {
    if (detail::own_place == nullptr) return;
    detail::OwnMaskDoor own_mask{};
    // Other code changed the mask of the thread, so that mask counts.
    if (!(own_mask.read() == detail::own_place->cpus)) return;
    take_mask_back(own_mask, detail::own_place->allowed);
    is_wide_ = true;
}

WideMaskScope::~WideMaskScope() {
    if (is_wide_) static_cast<void>(detail::OwnMaskDoor{}.try_set(detail::own_place->cpus));
}

}  // namespace fixy::thread

// The bodies of the memory policy MPOL_LOCAL of a thread (fixy/os/LocalMemoryPolicy.h).
namespace fixy::thread::detail {

// The users of MPOL_LOCAL on the calling thread, and the answer of its last join.
struct OwnMemoryPolicy {
    ::foundation::core::BitSet<kMemoryPolicyUsers> users{};
    MemoryPolicyAnswer last_answer = MemoryPolicyAnswer::not_joined;
    ::foundation::core::FixedArray<std::uint8_t, 7> padding{};
};
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local OwnMemoryPolicy own_memory_policy{};

// True once a thread registered the hook of a fork for the policy.
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::Atomic<bool> is_policy_hook_registered{false};

namespace {

using PolicyRead = ::foundation::core::Result<::fixy::numa::ThreadMemoryPolicy, ::foundation::os::Errno>;

[[nodiscard]] PolicyRead read_policy_of_thread() noexcept {
    return ::fixy::detail::get_mempolicy_sys(
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::get_mempolicy, start_syscall_atoms>());
}

// Gives the calling thread a policy with no nodes.  False for a refused call.
[[nodiscard]] bool try_set_policy(::fixy::numa::ThreadPolicyKind kind) noexcept {
    return ::fixy::detail::set_mempolicy_sys(
               ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::set_mempolicy, start_syscall_atoms>(),
               ::fixy::numa::ThreadMemoryPolicy{.kind = kind})
        .is_ok();
}

// Gives the default policy back, when the thread still has MPOL_LOCAL.
void give_default_policy_back() noexcept {
    bool const is_local = read_policy_of_thread().is_ok_and([](::fixy::numa::ThreadMemoryPolicy const& found) noexcept {
        return found.kind == ::fixy::numa::ThreadPolicyKind::local;
    });
    if (is_local) static_cast<void>(try_set_policy(::fixy::numa::ThreadPolicyKind::first_touch));
}

// The child of a fork has the policy and the users of the thread that made it.  Its users are the ones of the parent,
// so the child drops them.
void forget_policy_users_in_child() noexcept {
    if (own_memory_policy.users.is_empty()) return;
    own_memory_policy = OwnMemoryPolicy{};
    give_default_policy_back();
}

// Registers the hook one time.  A second thread does not wait for the first one, so a fork between the two steps of the
// first thread leaves MPOL_LOCAL in its child.  A wait would never end in a child whose parent was in that place.
[[nodiscard]] bool register_policy_hook() noexcept {
    if (is_policy_hook_registered.exchange_acq_rel(true)) return true;
    if (run_in_fork_child_(&forget_policy_users_in_child).is_ok()) return true;
    is_policy_hook_registered.store_release(false);
    return false;
}

// Gives MPOL_LOCAL to a thread that has the policy of the kind, and adds the user.
[[nodiscard]] MemoryPolicyAnswer add_policy_user(::fixy::numa::ThreadPolicyKind found, MemoryPolicyUser user) noexcept {
    bool const is_of_door = found == ::fixy::numa::ThreadPolicyKind::local && !own_memory_policy.users.is_empty();
    if (!is_of_door) {
        if (found != ::fixy::numa::ThreadPolicyKind::first_touch) return MemoryPolicyAnswer::own_policy;
        if (!register_policy_hook() || !try_set_policy(::fixy::numa::ThreadPolicyKind::local))
            return MemoryPolicyAnswer::refused;
    }
    own_memory_policy.users.set(user);
    return MemoryPolicyAnswer::local;
}

// The answer for a read that gave no policy.  The door of the read has no name for the policy word or for one of the
// nodes, so the program gave the thread that policy.  Each other error is a refusal.
[[nodiscard]] MemoryPolicyAnswer answer_of_no_read(::foundation::os::Errno error) noexcept {
    bool const is_unnamed = error == ::foundation::os::Errno::eopnotsupp || error == ::foundation::os::Errno::eoverflow;
    return is_unnamed ? MemoryPolicyAnswer::own_policy : MemoryPolicyAnswer::refused;
}

[[nodiscard]] MemoryPolicyAnswer change_policy_for(MemoryNodeCount nodes, MemoryPolicyUser user) noexcept {
    if (nodes.raw() <= 1) return MemoryPolicyAnswer::one_node;
    return read_policy_of_thread().match(
        [user](::fixy::numa::ThreadMemoryPolicy found) noexcept { return add_policy_user(found.kind, user); },
        [](::foundation::os::Errno error) noexcept { return answer_of_no_read(error); });
}

}  // namespace

MemoryPolicyAnswer join_local_memory_policy_(MemoryNodeCount nodes, MemoryPolicyUser user) noexcept {
    own_memory_policy.last_answer = change_policy_for(nodes, user);
    return own_memory_policy.last_answer;
}

void forget_policy_answer_() noexcept { own_memory_policy.last_answer = MemoryPolicyAnswer::not_joined; }

}  // namespace fixy::thread::detail

namespace fixy::thread {

void hand_over_local_memory_policy(MemoryPolicyUser from, MemoryPolicyUser to) noexcept {
    detail::OwnMemoryPolicy& own = detail::own_memory_policy;
    if (!own.users.test(from)) return;
    own.users.reset(from);
    own.users.set(to);
}

void leave_local_memory_policy(MemoryPolicyUser user) noexcept {
    detail::OwnMemoryPolicy& own = detail::own_memory_policy;
    if (!own.users.test(user)) return;
    own.users.reset(user);
    if (own.users.is_empty()) detail::give_default_policy_back();
}

MemoryPolicyAnswer memory_policy_of(MemoryPolicyUser user) noexcept {
    detail::OwnMemoryPolicy const& own = detail::own_memory_policy;
    if (own.users.test(user)) return MemoryPolicyAnswer::local;
    return own.last_answer == MemoryPolicyAnswer::local ? MemoryPolicyAnswer::not_joined : own.last_answer;
}

}  // namespace fixy::thread
