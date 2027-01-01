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
// Scarce memory
//   While memory is free, the helper gives no page of a sleeping thread to the kernel, because the thread would
//   pay for it when it wakes.  In a cgroup with a limit, the kernel ends a program as soon as the use hits the
//   limit and no page can go, about one millisecond after that hit.  So the helper sleeps on the events of each
//   level of the cgroup (foundation/os/EventFiles.h), and the first hit wakes it, also when another program
//   takes the memory and each thread of this one sleeps.  It reads the pages of the level, and when they are
//   scarce, the purger offers the free pages of the sleeping threads at once, as many as detail::LimitMeter
//   says (the visits of foundation/alloc/HeapState.h).  While no limit is hit, the helper reads nothing.  It
//   opens these files after its first generations, because no thread counts as sleeping before them.
//   A host with no limit has no such event, and a trigger on /proc/pressure/memory comes after the end of a
//   program there.  So a program on such a host offers no page of a sleeping thread.  The same holds on a
//   kernel that refuses a table of descriptors for one thread, in a build with ThreadSanitizer, and in a
//   program whose filter of system calls refuses the sleep on the files.  It also holds in a program that has
//   a message queue or a file of a network file system open at the start of the watch (the copies of the
//   program of foundation/os/EventFiles.h).
//   While the pipeline of a Vigil runs, its publish stage is the purger of the host for its whole life.  The
//   answer of the helper then finds no purger and offers nothing.  The stage offers the pages in its next step,
//   which comes up to one decay time later, and the kernel can end a program before that.
//   Some programs that take memory at full speed at the same moment can use up the offered pages before the
//   next answer of the helper.  The kernel can then still end one of them, or this program.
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
//   One take can wait for the helper: the one of a thread that slept for two decay times or more, while memory
//   runs out.  The helper then offers the free pages of its heap to the kernel in its place (the visits of
//   foundation/alloc/HeapState.h).  When the thread wakes in the middle of that, its first slow path waits
//   for the walk of one chunk, and a take of a page of that call waits for its end.  The helper has the
//   scheduling policy of an ordinary thread.  So real-time threads that hold each CPU make the wait longer,
//   and nothing bounds it.  A take from a bin and a release into a bin never wait.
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

#include <fixy/os/Cgroup.h>
#include <fixy/os/Futex.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/EventFiles.h>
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
                                       ::foundation::core::Option<::fixy::futex::Deadline> deadline) noexcept;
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

// What the hits of the limit of one level mean, from the pages of the level at each hit (the pages of a level of
// fixy/os/Cgroup.h).  It reads no clock and no file.
//
//   - A level that keeps much file cache hits its limit all the time, and the kernel takes the cache back.  Then nothing
//     is short, and the level gets a pause, in which its hits wake nobody.  The first pause is the time in which a fast
//     thread takes half of the cache.  The next hit after a pause that finds as much cache gives a pause of four times
//     the length, up to kLongestPause.  When the cache shrinks, a program takes the memory, so the pause is short again.
//     A program that takes all of the cache inside of a long pause meets the limit with no answer.
//   - A level with little file cache is short at each hit.  The kernel then ends a program as soon as it finds no page to
//     take.  So the program keeps a reserve of offered pages in the level.  The reserve is two times as large when less
//     than half of it was left at the next hit, because the use then grows faster than the hits come.
//   - The read of the pages takes up to a millisecond, because the kernel adds the counts of each CPU, and the kernel can
//     end a program before that.  So the helper answers the first hit with kFirstAnswer, and then it reads.  Later it
//     reads first, because the last reading found file cache, or it made a reserve.
//   - A sleep with no hit ends the shortage and forgets the readings.  A sleep in a pause tells nothing.
class LimitMeter final {
public:
    static constexpr std::uint64_t kAmpleCache = std::uint64_t{64} << 20;
    static constexpr std::uint64_t kFirstAnswer = std::uint64_t{2} << 20;
    // A thread that writes fresh pages takes the first reserve in about 130 ms.  In that time, the kernel tells about ten
    // hits.
    static constexpr std::uint64_t kFirstReserve = std::uint64_t{256} << 20;
    // Ten minutes, so the readings of a level full of file cache cost less than the usual wakes of the helper.
    static constexpr std::uint64_t kLongestPause = 600000000000;

    // True when the helper has to offer pages before it reads the ones of the level.
    [[nodiscard]] constexpr bool has_to_answer_first() const noexcept { return !has_reading_; }

    // Takes a hit, and gives the bytes of offered pages that the kernel has to find in the level, or zero for a level
    // that is not short.
    [[nodiscard]] constexpr std::uint64_t note_hit(::fixy::cgroup::LevelPages pages) noexcept {
        std::uint64_t const cache = pages.cache.raw();
        if (cache < kAmpleCache) {
            bool const is_too_small = reserve_ != 0 && pages.offered.raw() < reserve_ / 2;
            if (is_too_small) reserve_ = ::foundation::core::saturating_add(reserve_, reserve_);
            if (reserve_ == 0) reserve_ = kFirstReserve;
            pause_ = 0;
            pause_left_ = 0;
        } else {
            // One thread that writes fresh pages of 4 KiB takes two bytes in a nanosecond on an EPYC 9754.
            std::uint64_t const time_to_half = cache / 4;
            bool const shrinks = cache < last_cache_ - last_cache_ / 4;
            std::uint64_t const longer = shrinks ? 0 : ::foundation::core::saturating_mul(pause_, std::uint64_t{4});
            pause_ = ::foundation::core::min(::foundation::core::max(longer, time_to_half), kLongestPause);
            pause_left_ = pause_;
            reserve_ = 0;
        }
        last_cache_ = cache;
        has_reading_ = true;
        return reserve_;
    }

    // Lets some nanoseconds of a sleep pass.
    constexpr void pass(std::uint64_t nanoseconds) noexcept {
        pause_left_ = ::foundation::core::saturating_sub(pause_left_, nanoseconds);
    }

    // Takes the end of a sleep with no hit.
    constexpr void note_quiet_sleep() noexcept {
        if (pause_left_ == 0) *this = LimitMeter{};
    }

    // The nanoseconds up to the end of the pause, or zero when a hit wakes the helper.
    [[nodiscard]] constexpr std::uint64_t pause_left() const noexcept { return pause_left_; }

private:
    std::uint64_t reserve_ = 0;
    std::uint64_t last_cache_ = 0;
    std::uint64_t pause_ = 0;
    std::uint64_t pause_left_ = 0;
    bool has_reading_ = false;
    std::uint8_t padding_[7]{};
};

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
    // The way to wake a helper that sleeps on event files.  The helper writes it before its first such sleep and
    // clears it before its end.  Only a thread that has the turn and finds the helper running uses it.
    ::foundation::core::Atomic<::foundation::os::EventWaker> waker{};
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
// thread lets the helper end.  When the host refuses each way to wake a helper that sleeps on files (the wake of
// foundation/os/EventFiles.h), the call waits for the end of that sleep, at most two decay times.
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
