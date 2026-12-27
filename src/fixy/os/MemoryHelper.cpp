// The bodies of the memory helper of the process (fixy/os/MemoryHelper.h).

#include <fixy/os/MemoryHelper.h>

#include <fixy/Ctx.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/Futex.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/RawThread.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Signal.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/NoObject.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/Purge.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>
#include <foundation/reflect/TypeList.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::pages::detail {

// The calls that this file issues with no context, because a take of the allocator has none: the waits on
// the two words, their wakes, and the yield of a join.
using helper_syscall_atoms =
    ::foundation::reflect::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::futex>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_yield>>;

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
using ::foundation::alloc::MemoryHelperTurn;
using ::foundation::alloc::MemoryHelperTurnProof;

constexpr ::fixy::thread::ThreadName kHelperName{"crucible-memory"};

// The generations with no page to return after which the helper sleeps for two decay times.
constexpr std::uint32_t kIdleFlips = 2;

[[nodiscard]] ::fixy::futex::FutexKey futex_key() noexcept {
    return ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex, helper_syscall_atoms>();
}

// Sleeps while the word holds expected, until a wake or the deadline.
template <class State>
WaitEnd sleep_on(StateWord<State> const& word, State expected,
                 core::Option<Deadline> deadline = core::Option<Deadline>{}) noexcept {
    return ::fixy::futex::detail::wait_on(futex_key(), word, expected, std::move(deadline))
        .expect("the kernel lets a thread sleep on a word of the memory helper");
}

template <class State>
void wake_each(StateWord<State> const& word) noexcept {
    static_cast<void>(::fixy::futex::detail::wake_waiters(futex_key(), word, ::fixy::futex::detail::kAllWaiters)
                          .expect("the kernel wakes the threads that sleep on a word of the memory helper"));
}

}  // namespace

void run_memory_helper_() noexcept;

}  // namespace fixy::pages::detail

// The turn of the memory helper (the words of fixy/os/MemoryHelper.h).  A body gets the proof for its call,
// and no other code makes one.  The home row of utils/rule-table.txt names this file as the one home of the
// class.
class foundation::alloc::MemoryHelperTurn final : ::foundation::NoObject<MemoryHelperTurn> {
    using Turn = ::fixy::pages::detail::HelperTurn;

public:
    // Waits for the turn, and runs body with it.
    template <class Body>
    static void run_with(Body const& body) noexcept {
        ::fixy::futex::StateWord<Turn>& word = ::fixy::pages::detail::memory_helper_cell.turn;
        // A thread that slept marks the word again, because one more thread can sleep.
        if (!word.try_move_acq_rel(Turn::free, Turn::taken)) {
            while (word.exchange_acq_rel(Turn::waited) != Turn::free)
                static_cast<void>(::fixy::pages::detail::sleep_on(word, Turn::waited));
        }
        body(MemoryHelperTurnProof{});
        give_();
    }

    // Runs body when no other thread has the turn, and gives false else.
    template <class Body>
    [[nodiscard]] static bool try_run_with(Body const& body) noexcept {
        if (!::fixy::pages::detail::memory_helper_cell.turn.try_move_acq_rel(Turn::free, Turn::taken)) return false;
        body(MemoryHelperTurnProof{});
        give_();
        return true;
    }

    [[nodiscard]] static constexpr ::fixy::thread::RawThreadKey
    thread_key(MemoryHelperTurnProof const& /*turn*/) noexcept {
        return ::fixy::thread::RawThreadKey{};
    }

private:
    static void give_() noexcept {
        ::fixy::futex::StateWord<Turn>& word = ::fixy::pages::detail::memory_helper_cell.turn;
        if (word.exchange_acq_rel(Turn::free) == Turn::waited) ::fixy::pages::detail::wake_each(word);
    }
};

namespace fixy::pages::detail {

namespace {

// ── The side of the thread with the turn ───────────────────────────────

// Waits until the kernel ended the thread that wrote ended, and joins it.  That thread waits for nothing
// after its last look, which takes no turn while this thread has it.  So the wait takes some microseconds, and
// a yield lets an ordinary thread on the same CPU run.
void join_ended_helper(MemoryHelperTurnProof const& turn) noexcept {
    MemoryHelperCell& cell = memory_helper_cell;
    for (;;) {
        int const code = ::fixy::thread::detail::try_join_thread(MemoryHelperTurn::thread_key(turn), cell.handle);
        if (code == 0) break;
        CRUCIBLE_FATAL_INVARIANT(os::error_of_code(code) == os::Errno::ebusy);
        ::fixy::sched::detail::sched_yield_sys(
            ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_yield, helper_syscall_atoms>());
    }
    cell.run.store_release(HelperRun::none);
}

void* run_on_helper_thread(void* /*argument*/) noexcept {
    run_memory_helper_();
    return nullptr;
}

// Starts the thread of the helper and writes its handle.  False when the host refuses it.
[[nodiscard]] bool start_thread_of_helper(MemoryHelperTurnProof const& turn, std::uint64_t& handle) noexcept {
    // The new thread inherits the mask.
    ::fixy::signal::HeldSignals const signals = ::fixy::signal::HeldSignals::hold_on_calling_thread();
    if (!signals.are_held()) return false;
    auto start_one = [&handle](::fixy::thread::detail::StartAttributes& attributes) noexcept -> int {
        return ::fixy::thread::detail::start_thread(attributes, handle, &run_on_helper_thread, nullptr);
    };
    auto const is_started_with = [&turn, &start_one](::fixy::thread::StartPolicy policy) noexcept {
        return ::fixy::thread::detail::with_start_attributes(MemoryHelperTurn::thread_key(turn),
                                                             ::fixy::thread::ThreadOptions{}, policy,
                                                             ::fixy::thread::detail::AttributesCall{start_one})
            == 0;
    };
    // The kernel lets no thread with the policy SCHED_IDLE give SCHED_OTHER to another one.
    return is_started_with(::fixy::thread::StartPolicy::ordinary)
        || is_started_with(::fixy::thread::StartPolicy::inherit);
}

// The held bytes at which a start comes again after a refusal.
[[nodiscard]] core::ByteCount next_start_bytes() noexcept {
    return core::ByteCount{alloc::process_held_memory.held().raw() + kHelperStartBytes.raw()};
}

void answer_takes() noexcept;

// Starts the helper when a take passed the limit.  The start is silent while a helper runs, so none runs then.
void start_past_limit(MemoryHelperTurnProof const& turn) noexcept {
    MemoryHelperCell& cell = memory_helper_cell;
    if (!alloc::process_held_memory.is_past_limit()) return;
    if (cell.run.load_acquire() == HelperRun::ended) join_ended_helper(turn);
    alloc::process_held_memory.silence(turn);
    cell.run.store_release(HelperRun::runs);
    if (start_thread_of_helper(turn, cell.handle)) {
        static_cast<void>(cell.starts.fetch_add_acq_rel(1));
        return;
    }
    static_cast<void>(cell.refused_starts.fetch_add_acq_rel(1));
    cell.run.store_release(HelperRun::none);
    alloc::process_held_memory.arm(turn, next_start_bytes(), &answer_takes);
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

// Ends the helper, and lets the first take past the limit start the next one.  False when a take passed the
// limit before the last look, and the helper then goes on.
[[nodiscard]] bool try_end(core::ByteCount limit) noexcept {
    StateWord<HelperRun>& run = memory_helper_cell.run;
    MemoryHelperTurn::run_with([&run, limit](MemoryHelperTurnProof const& turn) noexcept {
        if (memory_helper_cell.setting.load_acquire() == MemoryHelper::on)
            alloc::process_held_memory.arm(turn, limit, &answer_takes);
        run.store_release(HelperRun::ended);
        wake_each(run);
    });
    bool goes_on = false;
    while (!goes_on && alloc::process_held_memory.is_past_limit()) {
        bool const had_turn =
            MemoryHelperTurn::try_run_with([&run, &goes_on](MemoryHelperTurnProof const& turn) noexcept {
                goes_on = alloc::process_held_memory.is_past_limit();
                if (!goes_on) return;
                alloc::process_held_memory.silence(turn);
                run.store_release(HelperRun::runs);
            });
        // The thread that has the turn looks after its end, and it can wait for the end of this thread.
        if (!had_turn) return true;
    }
    return !goes_on;
}

// Sleeps until the deadline.  False when the thread is to end.
[[nodiscard]] bool sleep_until(Deadline deadline) noexcept {
    StateWord<HelperRun> const& run = memory_helper_cell.run;
    while (run.load_acquire() == HelperRun::runs) {
        if (sleep_on(run, HelperRun::runs, core::Option<Deadline>::some(deadline)) == WaitEnd::deadline_passed)
            return true;
    }
    return false;
}

// How the purge of one generation ended.
enum class GenerationEnd : std::uint8_t {
    returned_pages,
    // The generation held no page to return, or another purger of the host lives and does the work.
    returned_none,
    // The thread is to end.
    stops,
};

// The steps of the purge until the flip.  Each step claims the purger for itself.
template <class Ctx>
[[nodiscard]] GenerationEnd purge_generation(Ctx const& ctx) noexcept {
    bool has_returned = false;
    while (memory_helper_cell.run.load_acquire() == HelperRun::runs) {
        alloc::PurgeStep step{};
        bool const has_purger =
            with_host_chunk_purger(ctx, [&ctx, &step](HostChunkPurger& purger) noexcept { step = purger.step(ctx); });
        if (!has_purger) return GenerationEnd::returned_none;
        has_returned = has_returned || step.census.purged_chunks.raw() + step.census.purged_spans.raw() != 0;
        if (step.progress == alloc::PurgeProgress::flipped)
            return has_returned ? GenerationEnd::returned_pages : GenerationEnd::returned_none;
    }
    return GenerationEnd::stops;
}

[[nodiscard]] std::uint64_t decay_of_helper() noexcept {
    std::uint64_t const stated = memory_helper_cell.decay.load_acquire();
    return stated == 0 ? kHostChunkDecay.raw() : stated;
}

template <class Ctx>
void run_periods(Ctx const& ctx) noexcept {
    auto const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx);
    std::uint64_t const decay = decay_of_helper();
    std::uint32_t idle_flips = 0;
    for (;;) {
        std::uint64_t const period = idle_flips < kIdleFlips ? decay : 2 * decay;
        core::Option<Deadline> deadline = Deadline::from_now(nondet, period);
        // With no clock, the helper cannot sleep for a period.
        if (deadline.is_none()) {
            if (try_end(next_start_bytes())) return;
            continue;
        }
        GenerationEnd const end = sleep_until(std::move(deadline).expect("the test above found a deadline"))
                                    ? purge_generation(ctx)
                                    : GenerationEnd::stops;
        idle_flips = end == GenerationEnd::returned_none ? idle_flips + 1 : 0;
        bool const has_work = alloc::process_held_memory.held() >= kHelperEndBytes;
        if (has_work && end != GenerationEnd::stops) continue;
        if (try_end(kHelperStartBytes)) return;
    }
}

}  // namespace

void run_memory_helper_() noexcept {
    ::fixy::signal::open_fault_signals();
    ::fixy::thread::detail::name_calling_thread(kHelperName);
    ::fixy::BgLoadCtx const ctx{eff::host::BackgroundOwner::mint_background_context()};
    run_periods(ctx);
}

void set_memory_helper_(MemoryHelper setting) noexcept {
    MemoryHelperCell& cell = memory_helper_cell;
    MemoryHelperTurn::run_with([&cell, setting](MemoryHelperTurnProof const& turn) noexcept {
        cell.setting.store_release(setting);
        HelperRun const seen = cell.run.load_acquire();
        if (setting == MemoryHelper::on) {
            // A thread that is to end reads the setting at its end.
            if (seen == HelperRun::none || seen == HelperRun::ended)
                alloc::process_held_memory.arm(turn, kHelperStartBytes, &answer_takes);
            return;
        }
        alloc::process_held_memory.silence(turn);
        if (seen != HelperRun::runs) return;
        cell.run.store_release(HelperRun::stops);
        wake_each(cell.run);
    });
    answer_takes();
    if (setting == MemoryHelper::on) return;
    // The helper takes the turn at its end, so this thread gives the turn before it waits.
    while (cell.run.load_acquire() == HelperRun::stops)
        static_cast<void>(sleep_on(cell.run, HelperRun::stops));
    MemoryHelperTurn::run_with([&cell](MemoryHelperTurnProof const& turn) noexcept {
        if (cell.run.load_acquire() == HelperRun::ended) join_ended_helper(turn);
    });
    answer_takes();
}

}  // namespace fixy::pages::detail
