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
// the two words, their wakes, and the read of the policy of a starter.
using helper_syscall_atoms =
    ::foundation::reflect::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::futex>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getattr>>;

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

// Sleeps while the word of the turn holds expected, until a wake.
void sleep_on_turn(StateWord<HelperTurn> const& word, HelperTurn expected) noexcept {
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
                                ::foundation::core::Option<::fixy::futex::Deadline> deadline) const noexcept {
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

// One try of the join of a thread that wrote ended, and true for no thread.  The caller drops the handle of a
// thread that it joined.  Such a thread waits for nothing after its last look, so its exit needs only a CPU.
[[nodiscard]] bool try_join(MemoryHelperTurnProof const& turn, MemoryHelperThread::Handle handle) noexcept {
    return handle.match(
        [&turn](std::uint64_t ended) noexcept {
            int const code = ::fixy::thread::detail::try_join_thread(MemoryHelperTurn::thread_key(turn), ended);
            CRUCIBLE_FATAL_INVARIANT(code == 0 || os::error_of_code(code) == os::Errno::ebusy);
            return code == 0;
        },
        []() noexcept { return true; });
}

// The sleep between two tries of a join.  The exit of a thread takes some microseconds on a free CPU.  A sleep
// gives that thread the CPU, also when the thread that waits has a real-time policy.
constexpr std::uint64_t kJoinSleep = 50000;

// Sleeps for kJoinSleep, or until the state changes.
void sleep_before_next_join(eff::cap::Nondet nondet) noexcept {
    MemoryHelperThread const& thread = memory_helper_cell.thread;
    MemoryHelperRun const seen = thread.run();
    Deadline::from_now(nondet, kJoinSleep)
        .match(
            [&thread, seen](Deadline end) noexcept {
                static_cast<void>(thread.sleep_while(futex_key(), seen, core::Option<Deadline>::some(std::move(end))));
            },
            // With no clock, the thread asks again at once.
            []() noexcept { CRUCIBLE_SPIN_PAUSE; });
}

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

// Starts the thread of the helper, and gives its handle, or none when the host refuses the start.
[[nodiscard]] MemoryHelperThread::Handle start_thread_of_helper(MemoryHelperTurnProof const& turn) noexcept {
    core::Option<::fixy::thread::StartPolicy> found = policy_of_helper();
    // The new thread inherits the mask.
    ::fixy::signal::HeldSignals const signals = ::fixy::signal::HeldSignals::hold_on_calling_thread();
    if (found.is_none() || !signals.are_held()) return core::none;
    ::fixy::thread::StartPolicy const policy = std::move(found).expect("the test above found the policy");
    std::uint64_t handle = 0;
    auto start_one = [&handle](::fixy::thread::detail::StartAttributes& attributes) noexcept -> int {
        return ::fixy::thread::detail::start_thread(attributes, handle, &run_on_helper_thread, nullptr);
    };
    int const code = ::fixy::thread::detail::with_start_attributes(MemoryHelperTurn::thread_key(turn),
                                                                   ::fixy::thread::ThreadOptions{}, policy,
                                                                   ::fixy::thread::detail::AttributesCall{start_one});
    return code == 0 ? core::some(handle) : MemoryHelperThread::Handle{};
}

// The held bytes at which a start comes again after a refusal.
[[nodiscard]] core::ByteCount next_start_bytes() noexcept {
    return core::ByteCount{alloc::process_held_memory.held().raw() + kHelperStartBytes.raw()};
}

void answer_takes() noexcept;

// Starts the helper when a take passed the limit.  It waits for no thread (no wait of a take of
// fixy/os/MemoryHelper.h): the new helper joins the last one, whose handle it finds under the turn.
void start_past_limit(MemoryHelperTurnProof const& turn) noexcept {
    MemoryHelperCell& cell = memory_helper_cell;
    if (!alloc::process_held_memory.is_past_limit()) return;
    // Each writer of the state and of the limit has the turn, and it arms a limit only while no helper runs.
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
            alloc::process_held_memory.arm(turn, next_start_bytes(), &answer_takes);
        });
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
    MemoryHelperThread& thread = memory_helper_cell.thread;
    MemoryHelperTurn::run_with([&thread, limit](MemoryHelperTurnProof const& turn) noexcept {
        if (memory_helper_cell.setting.load_acquire() == MemoryHelper::on)
            alloc::process_held_memory.arm(turn, limit, &answer_takes);
        thread.set_run(turn, MemoryHelperRun::ended);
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

// Joins the helper before this one, so one thread at a time purges, and no more than two live.
void join_last_helper(eff::cap::Nondet nondet) noexcept {
    MemoryHelperThread& thread = memory_helper_cell.thread;
    for (;;) {
        bool is_joined = false;
        MemoryHelperTurn::run_with([&thread, &is_joined](MemoryHelperTurnProof const& turn) noexcept {
            is_joined = try_join(turn, thread.last(turn));
            if (is_joined) thread.drop_last(turn);
        });
        if (is_joined) return;
        sleep_before_next_join(nondet);
    }
}

// Sleeps until the deadline.  False when the thread is to end.
[[nodiscard]] bool sleep_until(Deadline deadline) noexcept {
    MemoryHelperThread const& thread = memory_helper_cell.thread;
    while (thread.run() == MemoryHelperRun::runs) {
        core::Option<Deadline> end = core::Option<Deadline>::some(deadline);
        if (thread.sleep_while(futex_key(), MemoryHelperRun::runs, std::move(end)) == WaitEnd::deadline_passed)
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
    while (memory_helper_cell.thread.run() == MemoryHelperRun::runs) {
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
    join_last_helper(eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx));
    run_periods(ctx);
}

void set_memory_helper_(MemoryHelper setting, eff::cap::Nondet nondet) noexcept {
    MemoryHelperCell& cell = memory_helper_cell;
    MemoryHelperThread& thread = cell.thread;
    MemoryHelperTurn::run_with([&cell, &thread, setting](MemoryHelperTurnProof const& turn) noexcept {
        cell.setting.store_release(setting);
        MemoryHelperRun const seen = thread.run();
        if (setting == MemoryHelper::on) {
            // A thread that is to end reads the setting at its end.
            if (seen == MemoryHelperRun::none || seen == MemoryHelperRun::ended)
                alloc::process_held_memory.arm(turn, kHelperStartBytes, &answer_takes);
            return;
        }
        alloc::process_held_memory.silence(turn);
        if (seen != MemoryHelperRun::runs) return;
        thread.set_run(turn, MemoryHelperRun::stops);
        thread.wake_sleepers(futex_key());
    });
    answer_takes();
    if (setting == MemoryHelper::on) return;
    // The helper takes the turn at its end, so this thread gives the turn before it waits.
    while (thread.run() == MemoryHelperRun::stops)
        static_cast<void>(thread.sleep_while(futex_key(), MemoryHelperRun::stops, core::Option<Deadline>{}));
    for (;;) {
        bool is_through = false;
        MemoryHelperTurn::run_with([&thread, &is_through](MemoryHelperTurnProof const& turn) noexcept {
            // Another thread joined the helper, or a later setting let the takes start the next one.
            is_through = thread.run() != MemoryHelperRun::ended;
            if (is_through || !try_join(turn, thread.present(turn))) return;
            thread.drop_present(turn);
            thread.set_run(turn, MemoryHelperRun::none);
            is_through = true;
        });
        answer_takes();
        if (is_through) return;
        sleep_before_next_join(nondet);
    }
}

}  // namespace fixy::pages::detail
