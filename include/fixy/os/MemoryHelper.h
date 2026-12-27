#pragma once

// The memory helper: the one thread that the allocator starts for the process, which gives free
// memory back to the kernel when no pipeline of the program does it.
//
//   set_memory_helper(ctx, setting)   lets the helper start, or ends it and starts none
//   has_memory_helper()               true while the helper runs
//   memory_helper_counts()            the starts and the refused starts of the process
//   set_memory_helper_decay(ctx, decay)
//                                     the decay time of the later helpers, for a test
//
// Life
//   A take that maps memory or takes purged memory starts the helper when the allocator holds more
//   than kHelperStartBytes (foundation/alloc/HeldMemory.h).  The setting MemoryHelper::on starts it too,
//   when the allocator holds more at that time, because a program at rest makes no such take.  The helper
//   sleeps for one decay time, and then it takes one step of the purge after the other until the
//   generation flips.  After two generations with no page to return, it sleeps for two decay times.  It
//   ends when the allocator holds less than kHelperEndBytes.  More live memory keeps the helper.
//   A start that the host refuses comes again after kHelperStartBytes more.
//
// Another purger
//   The helper claims the purger of the host only for the time of a step (one purger of
//   fixy/os/ChunkPurger.h), so a pipeline that starts later gets it.  While that purger lives, the helper
//   sleeps, looks for the claim each two decay times and returns nothing.  So the free memory goes back
//   within four decay times after the end of that purger, also when no thread takes memory then.
//
// Thread
//   The helper has no hook of its end, no alternate signal stack and no heap (the memory helper of
//   fixy/os/RawThread.h).  Its steps take no thread slot, because a slot registers such a hook.  It has the
//   scheduling policy of the thread that starts it, but SCHED_OTHER when that thread is a real-time one (the
//   scheduling policy of fixy/os/ThreadTasks.h).  It inherits the CPUs of that thread.  So the helper of a
//   thread with one CPU shares that CPU with it.  The helper blocks the signals of the program (the held
//   signals of fixy/os/Signal.h).
//   Its stack has the size of each thread of the thread door, 8 MiB of address space.  The C library puts
//   the static thread storage of the program into that stack.  When the storage does not fit, the start is
//   refused.  The loop needs less than 64 KiB, also with a sanitizer.  A program whose storage leaves less than
//   that overflows the stack, as it does on each other thread of the door.
//
// Turn
//   The turn is a lock.  Only the thread that has it starts, stops and joins the helper, and only that thread
//   changes the start of foundation/alloc/HeldMemory.h.  Each of these functions takes the proof of the
//   turn, and so do the state of the thread and the handles.
//
// No wait of a take
//   A take waits for no other thread.  It does nothing when a different thread has the turn.  It also does not
//   wait for the exit of the last helper, which needs a CPU, and the thread of the take can have a higher
//   priority there.  So the take starts the next helper at once, and that helper joins the last one before
//   its first period.  The last one takes no more step then.  So at most two threads of the helper live at one
//   time, and at most one of them purges.
//
// Last look
//   A take can pass the limit while another thread has the turn.  The take then starts nothing.  So each
//   thread looks at the count one more time after it gave the turn, and it does the work of such a take.
//   The order of the two words closes the gap.  When the look does not see the bytes of the take, the
//   take comes after the look.  It then finds the turn free, or it finds a later thread that looks too.
//   The helper does the same at its end.  It lets the takes start a helper, gives the turn, and looks.  When
//   the allocator is past the limit then, the helper stays.  So no take is lost between the last look of a
//   helper and its end.
//
// Limits
//   The helper has no hook of a fork.  The words of a child tell of a helper that the child does not have.  So a
//   program that forks and goes on with no exec does not turn the helper on.
//   The C library ends a process at the end of its last thread, and the helper is a thread.  So a program whose
//   first thread ends before the process does not turn the helper on.
//
// Unload
//   Each shared library that links the base has the link option nodelete, so a dlclose leaves the
//   code of the helper mapped.
//
// This header is in the layer X3_os of utils/rule-table.txt.  src/fixy/os/MemoryHelper.cpp holds the
// bodies.

#include <fixy/os/Futex.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace fixy::pages {

// The held bytes past which a take starts the helper, and the ones below which the helper ends.
inline constexpr ::foundation::core::ByteCount kHelperStartBytes{std::size_t{10} << 20};
inline constexpr ::foundation::core::ByteCount kHelperEndBytes{std::size_t{5} << 20};

// The setting of the memory helper.  No take starts a helper before the first set_memory_helper of the
// process.
//
// MemoryHelper::on lets the allocator start one thread when it holds more than 10 MiB.  The process
// then has more than one thread, so unshare and setns refuse a new user namespace.  MemoryHelper::off ends the
// thread and starts none.  Free memory then goes back only through a pipeline or a purger of the program.
enum class MemoryHelper : std::uint32_t {
    off,
    on,
};

struct MemoryHelperCounts {
    std::uint64_t starts = 0;
    std::uint64_t refused_starts = 0;
};

// The state of the thread of the helper.
enum class MemoryHelperRun : std::uint32_t {
    // No thread.
    none,
    runs,
    // The thread is to end.
    stops,
    // The thread takes no more step.  It ends, or it goes back to runs after its last look.
    ended,
};

// The state of the helper and the handles of its threads.  Each thread can read the state and sleep on it.
// Each change, and each read of a handle, takes the proof of the turn.
class MemoryHelperThread final {
public:
    using TurnProof = ::foundation::alloc::MemoryHelperTurnProof;
    // The handle of a thread that nobody joined yet, or none.
    using Handle = ::foundation::core::Option<std::uint64_t>;

    constexpr MemoryHelperThread() noexcept = default;
    MemoryHelperThread(MemoryHelperThread const&) = delete("the process has one memory helper");
    MemoryHelperThread& operator=(MemoryHelperThread const&) = delete("the process has one memory helper");

    [[nodiscard]] MemoryHelperRun run() const noexcept { return run_.load_acquire(); }
    void set_run(TurnProof const& /*turn*/, MemoryHelperRun next) noexcept { run_.store_release(next); }

    // Sleeps while the state is expected, until a wake or the deadline.
    ::fixy::futex::WaitEnd sleep_while(::fixy::futex::FutexKey key, MemoryHelperRun expected,
                                       ::foundation::core::Option<::fixy::futex::Deadline> deadline) const noexcept;
    void wake_sleepers(::fixy::futex::FutexKey key) const noexcept;

    // The thread of each state but none.
    [[nodiscard]] Handle present(TurnProof const& /*turn*/) const noexcept { return present_; }
    // The thread before it, until the present one joined it.
    [[nodiscard]] Handle last(TurnProof const& /*turn*/) const noexcept { return last_; }

    // A next thread started, and it has the present one to join.
    void keep_started(TurnProof const& /*turn*/, std::uint64_t handle) noexcept {
        last_ = present_;
        present_ = ::foundation::core::some(handle);
    }
    // The two ends of a handle, after the join of its thread.
    void drop_present(TurnProof const& /*turn*/) noexcept { present_ = Handle{}; }
    void drop_last(TurnProof const& /*turn*/) noexcept { last_ = Handle{}; }

private:
    ::fixy::futex::StateWord<MemoryHelperRun> run_{MemoryHelperRun::none};
    Handle present_{};
    Handle last_{};
};

namespace detail {

// The turn.  waited tells the owner that a thread sleeps on the word.
enum class HelperTurn : std::uint32_t {
    free,
    taken,
    waited,
};

// The word of the turn, which only the class of the turn reads and writes.
class HelperTurnWord final {
public:
    constexpr HelperTurnWord() noexcept = default;

private:
    friend class ::foundation::alloc::MemoryHelperTurn;

    ::fixy::futex::StateWord<HelperTurn> word_{HelperTurn::free};
};

// The state of the helper of the process.
struct MemoryHelperCell {
    HelperTurnWord turn{};
    MemoryHelperThread thread{};
    ::fixy::futex::StateWord<MemoryHelper> setting{MemoryHelper::off};
    // The decay time in nanoseconds, or zero for kHostChunkDecay.
    ::foundation::core::Atomic<std::uint64_t> decay{std::uint64_t{0}};
    ::foundation::core::Atomic<std::uint64_t> starts{std::uint64_t{0}};
    ::foundation::core::Atomic<std::uint64_t> refused_starts{std::uint64_t{0}};
};

CRUCIBLE_PROCESS_WIDE inline constinit MemoryHelperCell memory_helper_cell{};

void set_memory_helper_(MemoryHelper setting, ::foundation::effects::cap::Nondet nondet) noexcept;

}  // namespace detail

// A context that sets the helper: it can start a thread and wait for its end, and it can read the clock for
// the sleeps of that wait.
template <class Ctx>
concept CtxSetsMemoryHelper = ::fixy::thread::CtxStartsThreads<Ctx> && ::fixy::futex::CtxMayUseFutex<Ctx>
                           && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Nondet>;

// Changes the setting of the process.  The call waits for the turn.  With off, it also waits for the end of a
// step of the purge that runs, and for the exit of the thread.  It sleeps in that time, so also a real-time
// thread lets the helper end.
template <class Ctx>
    requires CtxSetsMemoryHelper<Ctx>
void set_memory_helper(Ctx const& ctx, MemoryHelper setting) noexcept {
    detail::set_memory_helper_(
        setting, ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx));
}

[[nodiscard]] inline bool has_memory_helper() noexcept {
    return detail::memory_helper_cell.thread.run() == MemoryHelperRun::runs;
}

[[nodiscard]] inline MemoryHelperCounts memory_helper_counts() noexcept {
    return MemoryHelperCounts{.starts = detail::memory_helper_cell.starts.load_acquire(),
                              .refused_starts = detail::memory_helper_cell.refused_starts.load_acquire()};
}

// The decay time of each later helper, in place of kHostChunkDecay.
template <class Ctx>
    requires ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
void set_memory_helper_decay(Ctx const& /*ctx*/, ::foundation::os::Nanoseconds decay) noexcept {
    detail::memory_helper_cell.decay.store_release(decay.raw());
}

}  // namespace fixy::pages
