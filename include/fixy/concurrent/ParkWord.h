#pragma once

// A word on which one consumer parks, and which each notifier reads with one
// load after it stores its condition.  The consumer of a stream that a hot
// path feeds parks on it, such as the drain stage of a Vigil, which the
// record of each op feeds.
//
// Protocol
//   The word holds running or parked.  It is the store and the load of the
//   asymmetric fence of fixy/concurrent/AsymmetricFence.h:
//     notifier  stores its condition, runs light(), and loads the word
//               (notify).  A word that holds parked takes the cold wake: an
//               exchange to running, and a futex wake of the consumer.
//     consumer  stores parked, runs heavy(), and tests its condition
//               (park_unless).  A condition that holds stores running and
//               returns.  Otherwise the consumer waits on the word, with no
//               deadline, while it holds parked.
//   So a notifier that stored its condition before the consumer ran heavy()
//   has a condition that the test of the consumer reads, or the notifier
//   reads parked after its light() and wakes the consumer.  No wake is lost,
//   and the consumer needs no deadline.  The word holds running after each
//   return of park_unless, so a later park, such as the park of a pipeline
//   that starts again, starts with no stale parked mark.
//
// Wake from any thread
//   wake() wakes a parked consumer for a cause that no notify carries, such as
//   a stop.  The caller stores its cause first.  wake() runs a sequentially
//   consistent fence, then the exchange of the cold wake, so it needs no
//   light side of its own.
//
// Deadline
//   park_unless_until parks as park_unless does, and it also ends at a
//   deadline of the futex door (fixy/os/Futex.h), for a consumer that retries
//   its work at a time, such as a broker after a refused booking.  At the
//   deadline the consumer takes the word back with the exchange of the cold
//   wake.  A notifier whose exchange came first woke the consumer, and the
//   park ends with woken.  Otherwise it ends with deadline_passed, and a later
//   notifier reads running and issues no wake.  So many notifiers that race
//   one park issue at most one futex wake, with or without a deadline.
//
// Seed
//   A parked consumer waits on the address of the word, so the word does not
//   copy or move, and its owner builds it in place.  mint_park_seed takes the
//   key of the futex call from a context that may use the futex, with the
//   fence that the caller minted (mint_asymmetric_fence or mint_fenced_fence),
//   and gives a seed that copies.  The owner passes the seed to its
//   constructor, and the constructor of the word takes it.  A notifier on a
//   hot path, whose context owns no Block, wakes through the key of the word.
//
// The word is mutable, because notify() and wake() run on a reference to
// const of the owner of the word.  The fence and the key do not change after
// the construction.

#include <fixy/concurrent/AsymmetricFence.h>
#include <fixy/os/Futex.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>

#include <cstdint>

namespace fixy::concurrent {

class ParkSeed;

template <class Ctx>
    requires ::fixy::futex::CtxMayUseFutex<Ctx>
[[nodiscard]] ParkSeed mint_park_seed(Ctx const& ctx, AsymmetricFence fence) noexcept;

// A context that may park a consumer on a word: it may use the futex, and it
// owns Alloc, because a park flushes the outbox of the heap of the thread
// first (foundation/alloc/Outbox.h).  So a consumer that sleeps strands no
// envelope of a remote free.
template <class Ctx>
concept CtxMayParkOnWord = ::fixy::futex::CtxMayUseFutex<Ctx>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>;

// How a park with a deadline ended (the deadline).
enum class ParkEnd : std::uint8_t {
    had_work,  // the condition held after the heavy side, and no wait ran
    woken,  // a notify or a wake ended the wait
    deadline_passed,  // the deadline passed, and no notify came first
};

// The fence and the futex key of a word (the seed).  It copies.
class ParkSeed final {
private:
    ParkSeed(AsymmetricFence fence, ::fixy::futex::FutexKey key) noexcept : fence_{fence}, key_{key} {}

    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    friend ParkSeed mint_park_seed(Ctx const& ctx, AsymmetricFence fence) noexcept;
    friend class ParkWord;

    AsymmetricFence fence_;
    ::fixy::futex::FutexKey key_;
};

// Gives the seed of a word, with the key of the futex call from the context.
template <class Ctx>
    requires ::fixy::futex::CtxMayUseFutex<Ctx>
[[nodiscard]] ParkSeed mint_park_seed(Ctx const& ctx, AsymmetricFence fence) noexcept {
    return ParkSeed{fence, ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx)};
}

// The word of a parked consumer (the protocol).
class ParkWord final {
public:
    explicit ParkWord(ParkSeed seed) noexcept : fence_{seed.fence_}, key_{seed.key_} {}

    ParkWord(ParkWord const&) = delete("a parked consumer waits on the address of one word");
    ParkWord& operator=(ParkWord const&) = delete("a parked consumer waits on the address of one word");

    // The light side of a notifier, after the store of its condition.
    // Complexity: the light side of the fence and one load, and the cold wake
    // only when the consumer parks.
    CRUCIBLE_INLINE void notify() const noexcept {
        fence_.light();
        if (word_.load_acquire() == kParked) [[unlikely]]
            wake_parked_();
    }

    // Wakes a parked consumer for a cause that the caller stored first, from
    // any thread (wake from any thread).
    void wake() const noexcept {
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        wake_parked_();
    }

    // The consumer: parks until a notify or a wake, unless has_work(parts...)
    // holds after the heavy side of the fence (the protocol).  True when the
    // condition held and the consumer did not wait.  The parts are the state
    // that the check reads and that the caller owns, such as the end of a
    // channel, so the check captures no such end.
    template <class Ctx, class HasWork, class... Parts>
        requires CtxMayParkOnWord<Ctx> && requires(HasWork&& check, Parts&... parts) {
            { static_cast<HasWork&&>(check)(parts...) } noexcept;
            static_cast<bool>(static_cast<HasWork&&>(check)(parts...));
        }
    bool park_unless(Ctx const& ctx, HasWork&& has_work, Parts&... parts) const noexcept {
        // The consumer posts its open envelopes before it can park, so no
        // remote free waits in its outbox while it sleeps
        // (foundation/alloc/Outbox.h).
        ::foundation::alloc::OutboxFlushed const flushed = ::foundation::alloc::flush_thread_outbox(
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx));
        static_cast<void>(flushed);
        word_.store_release(kParked);
        fence_.heavy();
        if (static_cast<bool>(::foundation::linear::call_lent(static_cast<HasWork&&>(has_work), parts...))) {
            word_.store_release(kRunning);
            return true;
        }
        while (word_.load_acquire() == kParked) {
            static_cast<void>(::fixy::futex::wait(ctx, word_, kParked));
        }
        return false;
    }

    // The consumer: parks as park_unless does, until a notify, a wake or the
    // deadline (the deadline).  The word holds running after each return.  A
    // handler of a signal does not move the deadline.  The futex door gives no
    // other error for a word of the process and a deadline of its clock, so
    // an error ends the process.
    template <class Ctx, class HasWork, class... Parts>
        requires CtxMayParkOnWord<Ctx> && requires(HasWork&& check, Parts&... parts) {
            { static_cast<HasWork&&>(check)(parts...) } noexcept;
            static_cast<bool>(static_cast<HasWork&&>(check)(parts...));
        }
    [[nodiscard]] ParkEnd park_unless_until(Ctx const& ctx, ::fixy::futex::Deadline deadline, HasWork&& has_work,
                                            Parts&... parts) const noexcept {
        ::foundation::alloc::OutboxFlushed const flushed = ::foundation::alloc::flush_thread_outbox(
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx));
        static_cast<void>(flushed);
        word_.store_release(kParked);
        fence_.heavy();
        if (static_cast<bool>(::foundation::linear::call_lent(static_cast<HasWork&&>(has_work), parts...))) {
            word_.store_release(kRunning);
            return ParkEnd::had_work;
        }
        while (word_.load_acquire() == kParked) {
            bool const has_passed =
                ::fixy::futex::wait(ctx, word_, kParked, ::foundation::core::some(deadline))
                    .match(
                        [](::fixy::futex::WaitEnd end) noexcept {
                            return end == ::fixy::futex::WaitEnd::deadline_passed;
                        },
                        [](::foundation::os::Errno) noexcept -> bool {
                            ::foundation::core::fatal("a futex wait of a park word failed: the word belongs to the "
                                                      "process and the deadline to its clock, so the kernel gives "
                                                      "no error");
                        });
            if (has_passed) return take_back_at_deadline_();
        }
        return ParkEnd::woken;
    }

    // The kind of the fence of the word.
    [[nodiscard]] FenceKind fence_kind() const noexcept { return fence_.kind(); }

    // The seed of the word: its fence and its key, for a second word of the
    // same owner, such as a second consumer that parks.
    [[nodiscard]] ParkSeed seed() const noexcept { return ParkSeed{fence_, key_}; }

private:
    static constexpr std::uint32_t kRunning = 0;
    static constexpr std::uint32_t kParked = 1;

    // The cold wake: the exchange to running, and the wake of the consumer when
    // the word held parked.  A futex wake on a word of the process does not
    // fail.
    CRUCIBLE_COLD void wake_parked_() const noexcept {
        if (word_.exchange_acq_rel(kRunning) == kParked) {
            static_cast<void>(::fixy::futex::detail::wake_waiters(key_, word_, 1));
        }
    }

    // The consumer takes the word back at its deadline with the exchange of the
    // cold wake.  A word that held running tells that a notifier took it
    // first and woke the consumer.
    [[nodiscard]] ParkEnd take_back_at_deadline_() const noexcept {
        return word_.exchange_acq_rel(kRunning) == kParked ? ParkEnd::deadline_passed : ParkEnd::woken;
    }

    mutable ::fixy::futex::FutexWord word_{kRunning};
    AsymmetricFence fence_;
    ::fixy::futex::FutexKey key_;
};

}  // namespace fixy::concurrent
