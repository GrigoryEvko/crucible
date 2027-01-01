// The bodies of the memory helper of the process (fixy/os/MemoryHelper.h).

#include <fixy/os/MemoryHelper.h>

#include <fixy/Ctx.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/Cgroup.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/Futex.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/RawThread.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Signal.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/NoObject.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/Purge.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/EventFiles.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/ProcessBarrier.h>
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
    MemoryHelperThread& thread = memory_helper_cell.thread;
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
    // Nobody looks at the memory after the end, so the purger of a pipeline makes no visit then.
    alloc::process_shortage.note_look(0, 0);
    MemoryHelperTurn::run_with([&thread, limit](MemoryHelperTurnProof const& turn) noexcept {
        if (memory_helper_cell.setting.load_acquire() == MemoryHelper::on)
            alloc::process_held_memory.arm(turn, limit, &answer_takes);
        // The kernel can give the number of this thread to a thread of the program after its end.
        memory_helper_cell.waker.store_release(os::EventWaker{});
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
    MemoryHelperThread& thread = memory_helper_cell.thread;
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
    alloc::PurgeCensus census{};
    while (memory_helper_cell.thread.run() == MemoryHelperRun::runs) {
        alloc::PurgeStep step{};
        bool const has_purger =
            with_host_chunk_purger(ctx, [&ctx, &step](HostChunkPurger& purger) noexcept { step = purger.step(ctx); });
        if (!has_purger) return GenerationEnd::returned_none;
        census = alloc::add_census(census, step.census);
        if (step.progress != alloc::PurgeProgress::flipped) continue;
        std::size_t const pages = census.purged_chunks.raw() + census.purged_spans.raw() + census.offered_pages.raw();
        return pages != 0 ? GenerationEnd::returned_pages : GenerationEnd::returned_none;
    }
    return GenerationEnd::stops;
}

[[nodiscard]] std::uint64_t decay_of_helper() noexcept {
    std::uint64_t const stated = memory_helper_cell.decay.load_acquire();
    return stated == 0 ? kHostChunkDecay.raw() : stated;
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
        // The kernel registers a process with many threads only after each CPU passed through its scheduler.  That can
        // take some milliseconds, which the first visit after a hit does not have.
        static_cast<void>(os::register_process_barrier().is_ok());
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

// The answer to a hit: the first pages, the read of the level, and then generations until the purger offered each missing
// page.  They are at most as many as the heap of a thread that fell asleep just before the hit needs to come to rest.
template <class Ctx>
[[nodiscard]] GenerationEnd answer_hit(Ctx const& ctx, LimitWatch& watch) noexcept {
    GenerationEnd end = watch.tell_first_answer() ? purge_generation(ctx) : GenerationEnd::returned_none;
    if (end == GenerationEnd::stops || !watch.tell_shortage(ctx)) return end;
    for (std::uint32_t round = 0; round <= alloc::kFlipsToRest; ++round) {
        GenerationEnd const next = purge_generation(ctx);
        if (next == GenerationEnd::stops) return next;
        if (next == GenerationEnd::returned_pages) end = next;
        if (alloc::process_shortage.is_covered()) break;
    }
    return end;
}

template <class Ctx>
void run_periods(Ctx const& ctx) noexcept {
    std::uint64_t const decay = decay_of_helper();
    std::uint32_t idle_flips = 0;
    // No heap is at rest before so many generations, so the helper could not answer a hit.
    std::uint32_t flips_to_watch = alloc::kFlipsToRest;
    LimitWatch watch{};
    for (;;) {
        PeriodEnd const slept = sleep_for_period(ctx, idle_flips < kIdleFlips ? decay : 2 * decay, watch);
        if (slept == PeriodEnd::no_clock) {
            if (try_end(next_start_bytes())) return;
            continue;
        }
        GenerationEnd end = GenerationEnd::stops;
        if (slept == PeriodEnd::over) end = purge_generation(ctx);
        if (slept == PeriodEnd::hit) end = answer_hit(ctx, watch);
        idle_flips = end == GenerationEnd::returned_none ? idle_flips + 1 : 0;
        bool const has_work = alloc::process_held_memory.held() >= kHelperEndBytes;
        if (has_work && end != GenerationEnd::stops) {
            if (flips_to_watch != 0 && --flips_to_watch == 0) watch.start(ctx);
            continue;
        }
        if (try_end(kHelperStartBytes)) return;
        watch.announce();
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
        // The helper takes the turn before it ends, so its files are open here.  With no /proc, it sees the stop at the
        // end of its period.
        static_cast<void>(os::detail::wake_event_sleeper_(cell.waker.load_acquire()).is_ok());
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
