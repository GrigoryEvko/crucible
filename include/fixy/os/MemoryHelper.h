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
//   policy SCHED_OTHER, also when a real-time thread starts it.  Only a thread with the policy SCHED_IDLE
//   gives the helper its own.  The helper blocks the signals of the program (the held signals of
//   fixy/os/Signal.h).
//   Its stack has the size of each thread of the thread door, 8 MiB of address space.  The C library puts
//   the static thread storage of the program into that stack.  When the storage does not fit, the start is
//   refused.  The loop needs less than 64 KiB, also with a sanitizer.  A program whose storage leaves less than
//   that overflows the stack, as it does on each other thread of the door.
//
// Words
//   turn is a lock.  Only the thread that has it starts, stops and joins the helper, and only that thread
//   changes the start of foundation/alloc/HeldMemory.h.  Each of these functions takes the proof of the
//   turn.  A take never waits for the turn.
//   run is the state of the thread.
//
// Last look
//   A take can pass the limit while another thread has the turn.  The take then starts nothing.  So each
//   thread looks at the count one more time after it gave the turn, and it does the work of such a take.
//   The order of the two words closes the gap.  When the look does not see the bytes of the take, the
//   take comes after the look.  It then finds the turn free, or it finds a later thread that looks too.
//   The helper does the same at its end.  It lets the takes start a helper, gives the turn, and looks.  When
//   the allocator is past the limit then, the helper stays.  So no take is lost between the last look of a
//   helper and its end.
//   A take that passes the limit after that look waits until the kernel ended the thread of the last helper.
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
#include <foundation/core/Atomic.h>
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

namespace detail {

// The turn (the words).  waited tells the owner that a thread sleeps on the word.
enum class HelperTurn : std::uint32_t {
    free,
    taken,
    waited,
};

// The state of the thread of the helper (the words).
enum class HelperRun : std::uint32_t {
    // No thread.
    none,
    runs,
    // The thread is to end.
    stops,
    // The thread takes no more step.  It ends, or it goes back to runs after its last look.
    ended,
};

// The state of the helper of the process.
struct MemoryHelperCell {
    ::fixy::futex::StateWord<HelperTurn> turn{HelperTurn::free};
    ::fixy::futex::StateWord<HelperRun> run{HelperRun::none};
    ::fixy::futex::StateWord<MemoryHelper> setting{MemoryHelper::off};
    // The decay time in nanoseconds, or zero for kHostChunkDecay.
    ::foundation::core::Atomic<std::uint64_t> decay{std::uint64_t{0}};
    ::foundation::core::Atomic<std::uint64_t> starts{std::uint64_t{0}};
    ::foundation::core::Atomic<std::uint64_t> refused_starts{std::uint64_t{0}};
    // The handle of the thread in each state but none.  Only the thread with the turn uses it.
    std::uint64_t handle = 0;
};

CRUCIBLE_PROCESS_WIDE inline constinit MemoryHelperCell memory_helper_cell{};

void set_memory_helper_(MemoryHelper setting) noexcept;

}  // namespace detail

// A context that sets the helper: it can start a thread and wait for its end.
template <class Ctx>
concept CtxSetsMemoryHelper = ::fixy::thread::CtxStartsThreads<Ctx> && ::fixy::futex::CtxMayUseFutex<Ctx>;

// Changes the setting of the process.  With off, the call waits for the end of the helper, thus at most for
// one step of the purge.
template <class Ctx>
    requires CtxSetsMemoryHelper<Ctx>
void set_memory_helper(Ctx const& /*ctx*/, MemoryHelper setting) noexcept {
    detail::set_memory_helper_(setting);
}

[[nodiscard]] inline bool has_memory_helper() noexcept {
    return detail::memory_helper_cell.run.load_acquire() == detail::HelperRun::runs;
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
