#pragma once

// The notify half of the one-wake protocol of a parked consumer: a word that
// holds running or parked, and the cold wake that ends a park.
//
//   word.wake_if_parked()   the notifier, after its own fence: one load, and
//                           the cold wake only when the word holds parked
//   word.wake_if_reached(position)
//                           the notifier of a stream, after its own fence: the
//                           cold wake only when the consumer parks and the
//                           stream reached the position of its park
//   word.wake()             a wake from any thread, for a cause that the
//                           caller stored first: a sequentially consistent
//                           fence, then the load of wake_if_parked
//   word.count_wakes()      the futex wakes that the word issued, for a test
//   word.count_sleeps()     the parks that passed their test and waited, for
//                           a test
//   wait_word_while(word, value)
//                           sleeps while a word of the process holds the
//                           value, for a waiter of the base with no context
//   wait_word_briefly(word, value, nap)
//                           the same sleep, which also ends after the time of
//                           the nap, and which tells if its time passed (NapEnd)
//   Nap                     the time of such a sleep, at most Nap::longest()
//   NapWord                 a word whose consumer naps, with no context and no
//                           fence of the notifier, which calls the kernel only
//                           for a consumer that sleeps
//   WaitGuess, CauseCame    what the consumer of a NapWord learned from its last
//                           waits: whether the next one should spin
//   wake_word_waiters(word) wakes each thread that waits on the word
//
// Word waits
//   A door of the base that runs with no context, such as the claim of an
//   extent of a chunk source (foundation/alloc/Window.h), cannot reach the
//   futex door of fixy/os/Futex.h, which takes a context.  So it waits on a
//   word of its own through wait_word_while, and the thread that changes the
//   word wakes each waiter with wake_word_waiters after its store.  A return
//   of the wait tells nothing: a wake, a signal, a word that holds another
//   value, and a wake with no cause all return.  So the caller reads its word
//   again, and waits again while its condition fails, as with a futex wait.
//   The kernel reads the word in the lock of its queue of waiters, so a wake
//   after the store of the caller is not lost.  The waits of the base share
//   this one door.
//
// Nap on a word
//   wait_word_briefly ends by itself, so a caller that no thread wakes goes on
//   after the nap.  Such a wait needs no fence against a notifier: a wake that
//   it misses costs the rest of one nap and never a hang.  The type Nap holds
//   the top of that price.  The kernel adds its timer slack to the nap, 50
//   microseconds for a thread that asked for no other one.  A nap takes at most
//   Nap::longest(), 16 milliseconds.
//
//   A wake before the end of the time cancels the timer of the nap.  On a CPU
//   with a tick, this costs nothing that shows.  On a CPU with no tick
//   (nohz_full), the timer is the next event of the CPU, so the kernel sets the
//   clock hardware again.  There the waiter sees its wake about 4 microseconds
//   later than in a wait with no time, on an EPYC 9754 under KVM.
//
// Word of a napper
//   A NapWord is the word of one consumer that has no context and naps.  It
//   holds one of three states:
//     running     the consumer does not wait, or it spins before its mark
//     pausing     the consumer marked the word, and it reads its condition some
//                 more times before it naps
//     sleeping    the consumer naps on the word, or it is about to
//
//   A notifier stores its condition and calls notify(): one load, and nothing
//   more while the word holds running.  In another state, it takes the word
//   back to running with one exchange.  The state that it took tells the rest,
//   because only a consumer that sleeps needs a call of the kernel.
//
//   The consumer goes from pausing to sleeping with one compare-and-swap, so
//   one side wins the word.  When the notifier takes pausing, the step to
//   sleeping fails, and the consumer reads its condition again in place of a
//   nap.  When the consumer was first, the notifier takes sleeping and wakes it.
//   A notifier that comes late can take the state of a later wait.  This costs
//   that wait one more round of pauses or the early end of one nap.  No wake is
//   lost, because the notifier of the later condition loads the word after its
//   own store.
//
//   The side of the consumer is exact.  A full fence of the processor stands
//   between the mark and the last reads, so no read runs before the mark is
//   visible.  Without that fence, both sides could read the old value.  The
//   fence costs nothing that counts, because the consumer is about to sleep.
//
//   The side of the notifier has no fence, because it can be a hot path.  Its
//   processor can run the load of the word before the store of the condition
//   leaves the store buffer.  Then it can miss a mark whose consumer does not
//   see the condition yet.  The store leaves the buffer some nanoseconds later,
//   and the reads of the consumer go on for about a microsecond, so they find
//   it.  A store that stays there longer costs the rest of one nap: the time of
//   the nap ends the wait, and no execution sleeps for ever.
//
// Guess of a napper
//   A spin before the nap catches a cause that comes soon, and it costs a cause
//   that comes late the whole spin and changes nothing else.  So the consumer keeps
//   a WaitGuess in its word: the share of its last waits whose cause came after the
//   spin.  A doze on the word reads it before the wait and changes it after the wait
//   (foundation/os/WaitEngine.h).  Only the consumer touches the guess, so it has a
//   cache line of its own.  Each notify reads the line of the word, and a store there
//   makes the end of a wait about 40 ns longer.
//
// Protocol
//   The consumer half is ParkWord of fixy/concurrent/ParkWord.h: the consumer
//   stores parked, runs the heavy side of its fence, tests its condition, and
//   waits on the word while it holds parked.  WakeWordDoor, which that header
//   defines, is the one door of the consumer to the word.  A notifier stores
//   its condition, runs the light side of the fence, and calls
//   wake_if_parked.  A notifier with no fence of its own calls wake.  The cold
//   wake takes the word back to running, and it issues one futex wake when the
//   word still held the mark that the notifier read.  So many notifiers that
//   race one park issue at most one futex wake, and a notifier that finds the
//   word running issues no system call.
//
// Position of a park
//   A consumer of a stream can park until the stream reaches a position, such
//   as the position at which a full batch waits.  The word then holds the mark
//   of that position, and the notifier compares it with the position of its
//   publish.  So a publish before the position reads the mark and issues no
//   wake.  A park for a cause with no position holds the mark of the position
//   0, and each notifier of such a word calls wake_if_parked.  A mark is odd, so
//   no mark is running, and it holds the low 31 bits of the position.  The
//   compare reads the distance of the two positions as a signed number, so it
//   is right while they are at most kMostDistance apart.  The owner of the
//   stream bounds that distance: a ring refuses an item past its capacity.
//
// Late notifier
//   A park can end by a deadline between the load of a notifier and its cold
//   wake, and the consumer can park again at a later position.  The cold wake
//   takes only the mark that the notifier read, so the late notifier leaves the
//   later park.  The notifier stored its cause before it read the old mark.  So
//   the test of the later park reads the cause, and no wake is lost, when a
//   fence of the notifier or the barrier of the later park orders the two.  A
//   later park with neither one can miss the cause.  It has a deadline, and
//   that deadline or a later notifier ends it (the brief park of
//   fixy/concurrent/ParkWord.h).
//
// Parked and asleep
//   "Parked" means that the consumer marked the word.  The consumer marks the
//   word before its heavy fence and before its test, so the word reads parked
//   also while the consumer can still find work and run on with no wait.  A
//   notifier whose cause the test of the consumer reads then finds the word
//   running and issues no wake, and that is the protocol.  So is_parked()
//   tells no test that the consumer waits.  The consumer counts a sleep after
//   its test fails and before its wait, and only a rise of count_sleeps()
//   tells that the consumer passed its test: from there the word holds parked
//   until a notifier takes it, so the next notify issues one wake.
//
// Fork
//   A word in memory that a child of fork() copies keeps the parked mark of
//   the parent in the child, where no consumer waits.  The first notify of
//   the child then issues one futex wake with no waiter, which is harmless:
//   it wakes nobody, and it leaves the word running.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  Its door file
// src/foundation/os/WakeWord.cpp issues the futex calls.

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>

#include <cstdint>

namespace foundation::os {

// The door of the consumer half to a word (the protocol).  This layer names no
// type of fixy, so the class has no definition here.  Its one definition is in
// fixy/concurrent/ParkWord.h, and an owner row of the rule home in
// utils/rule-table.txt names that header as its one home.
class WakeWordDoor;

// A position of a stream: the count of the items that its producer published
// (the position of a park).
struct WakePositionTag final {};
using WakePosition = ::foundation::core::Id<WakePositionTag, std::uint64_t>;

// The word of a parked consumer and its cold wake (the protocol).  It does not
// copy or move, because the consumer waits on its address.
class WakeWord final : ::foundation::Pinned<WakeWord> {
public:
    constexpr WakeWord() noexcept = default;

    // The most that the position of a publish and the position of a park can be
    // apart (the position of a park).
    static constexpr std::uint64_t kMostDistance = (std::uint64_t{1} << 30) - 1;

    // The notifier after the store of its condition and its own fence.
    // Complexity: one load, and the cold wake only when the word holds parked.
    CRUCIBLE_INLINE void wake_if_parked() const noexcept {
        std::uint32_t const mark = word_.load_acquire();
        if (mark != kRunning) [[unlikely]]
            wake_parked_(mark);
    }

    // The notifier of a stream, after the publish that moved the stream to the
    // position and its own fence.  Complexity: one load, one compare of two
    // positions while the consumer parks, and the cold wake only when the
    // stream reached the position of the park.
    CRUCIBLE_INLINE void wake_if_reached(WakePosition position) const noexcept {
        std::uint32_t const mark = word_.load_acquire();
        if (mark != kRunning) [[unlikely]] {
            if (is_reached_(mark, position)) wake_parked_(mark);
        }
    }

    // Wakes a parked consumer for a cause that the caller stored first, from
    // any thread.  The sequentially consistent fence orders the store of the
    // cause before the load of the word, against the heavy side of the
    // consumer, so a consumer that the load finds running reads the cause in
    // its test.  Complexity: one fence and one load, and the cold wake only
    // when the consumer parks.
    void wake() const noexcept {
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        wake_if_parked();
    }

    // True when the word holds parked, with acquire order: the consumer marked
    // the word, and it waits or is about to test its condition (parked and
    // asleep), for a test.
    [[nodiscard]] bool is_parked() const noexcept { return word_.load_acquire() != kRunning; }

    // The futex wakes that the word issued, modulo 2^32, with acquire order: a
    // test reads that a notifier that found the word running issued no system
    // call.
    [[nodiscard]] std::uint32_t count_wakes() const noexcept { return wakes_.load_acquire(); }

    // The parks of the consumer that passed their test and waited, modulo
    // 2^32, with acquire order (parked and asleep), for a test.
    [[nodiscard]] std::uint32_t count_sleeps() const noexcept { return sleeps_.load_acquire(); }

private:
    friend class WakeWordDoor;

    static constexpr std::uint32_t kRunning = 0;

    // The mark of a park at the position (the position of a park).
    [[nodiscard]] static constexpr std::uint32_t mark_of_(WakePosition position) noexcept {
        return static_cast<std::uint32_t>((position.raw() << 1) & 0xFFFFFFFFU) | 1U;
    }

    // True when a stream at the position reached the position of the mark: the
    // sign of the distance of the two marks.
    [[nodiscard]] static constexpr bool is_reached_(std::uint32_t mark, WakePosition position) noexcept {
        return ((mark_of_(position) - mark) & 0x80000000U) == 0;
    }

    // The cold wake: the word goes from the mark that the notifier read to
    // running, and then one futex wake.  A word that holds another mark
    // belongs to a later park, and the notifier leaves it (the late notifier).
    // A futex wake on a word of the process does not fail.
    CRUCIBLE_COLD void wake_parked_(std::uint32_t mark) const noexcept {
        if (word_.cas_acq_rel(mark, kRunning).is_ok()) issue_wake_();
    }

    // The futex wake of one waiter of the word, and the count of the wake
    // (src/foundation/os/WakeWord.cpp).
    void issue_wake_() const noexcept;

    mutable ::foundation::core::Atomic<std::uint32_t> word_{kRunning};
    mutable ::foundation::core::Atomic<std::uint32_t> wakes_{0U};
    mutable ::foundation::core::Atomic<std::uint32_t> sleeps_{0U};
};

// Sleeps while the word holds the value, until a wake of the word or a
// signal, and returns at once when the word holds another value (the word
// waits).  The caller reads the word again after each return.  The word
// belongs to the process, so the kernel gives no other error, and another
// answer ends the process.  The word is not const, because its thread enters the queue of
// the word and a wake that changes no value ends the sleep.  So the holder of a const word
// sees only what a write shows.  Complexity: one futex call.
void wait_word_while(::foundation::core::Atomic<std::uint32_t>& word, std::uint32_t value) noexcept;

// The time of a nap on a word: at least one microsecond, and at most 16
// milliseconds (nap on a word).
class Nap final {
public:
    // A nap of the microseconds, clamped to the range.
    [[nodiscard]] static constexpr Nap of_microseconds(std::uint32_t microseconds) noexcept {
        return Nap{microseconds < 1 ? 1 : (microseconds > kMostMicroseconds ? kMostMicroseconds : microseconds)};
    }
    [[nodiscard]] static constexpr Nap longest() noexcept { return Nap{kMostMicroseconds}; }

    [[nodiscard]] constexpr std::uint32_t microseconds() const noexcept { return microseconds_.raw(); }

    [[nodiscard]] friend constexpr bool operator==(Nap, Nap) noexcept = default;

private:
    static constexpr std::uint32_t kMostMicroseconds = 16000;

    // No byte route builds the range, so no nap is longer than the longest one.
    using Time = ::foundation::core::Ranged<1, kMostMicroseconds>;

    explicit constexpr Nap(std::uint32_t microseconds) noexcept
        : microseconds_{Time::check(microseconds).expect("each door of a nap clamps its time")} {}

    Time microseconds_;
};

// The end of a nap on a word (nap on a word).
enum class NapEnd : std::uint8_t {
    // The whole time of the nap passed.
    time_passed,
    // A wake, a signal or a word that held another value ended the sleep before its time.
    ended_early,
    // A notifier took the mark of a NapWord before the nap, so no sleep began.
    refused,
};

// Sleeps while the word holds the value, as wait_word_while does, and at most
// for the time of the nap (nap on a word).  The caller reads its condition
// again after each return, and only a caller that counts the time of its sleeps
// needs the end.  Complexity: one futex call.
[[nodiscard]] NapEnd wait_word_briefly(::foundation::core::Atomic<std::uint32_t>& word, std::uint32_t value,
                                       Nap nap) noexcept;

// Wakes each thread that waits on the word, after the store of the caller
// (the word waits).  Complexity: one futex call.
void wake_word_waiters(::foundation::core::Atomic<std::uint32_t> const& word) noexcept;

// When the cause of a wait came (guess of a napper): inside of the spin that the consumer
// makes or could have made, or after it.
enum class CauseCame : std::uint8_t {
    inside_the_spin,
    after_the_spin,
};

// The share of the last waits of one consumer whose cause came after the spin, in parts of
// 256 (guess of a napper).  A new wait weighs one eighth.  A guess of zero bytes is the one
// of a consumer that did not wait yet.
class WaitGuess final {
public:
    // Each consumer starts with a spin.
    constexpr WaitGuess() noexcept = default;

    // True when the next wait spins before it naps: the cause of at least one quarter of the
    // last waits came inside of the spin.
    [[nodiscard]] constexpr bool should_spin() const noexcept { return late_share_ <= kWhole - kWhole / 4; }

    // The guess after one more wait.  Each step rounds up, so equal waits in a row reach zero or
    // the whole share, and then the guess does not change.
    [[nodiscard]] constexpr WaitGuess after(CauseCame came) const noexcept {
        WaitGuess next = *this;
        if (came == CauseCame::after_the_spin) {
            next.late_share_ += (kWhole - late_share_ + kWeight - 1) / kWeight;
        } else {
            next.late_share_ -= (late_share_ + kWeight - 1) / kWeight;
        }
        return next;
    }

    [[nodiscard]] friend constexpr bool operator==(WaitGuess, WaitGuess) noexcept = default;

private:
    static constexpr std::uint32_t kWhole = 256;
    static constexpr std::uint32_t kWeight = 8;

    std::uint32_t late_share_ = 0;
};

// The brand of a Ref of a word of a napper (foundation/core/Ref.h).
struct NapWordBrand final {};

// The word of one consumer that naps (word of a napper).  It does not copy or
// move, because the consumer sleeps on its address.
class NapWord final : ::foundation::Pinned<NapWord> {
public:
    using brand_type = NapWordBrand;

    constexpr NapWord() noexcept = default;

    // The notifier after the store of its condition.  Complexity: one load, and
    // one exchange when the word is marked, and one futex call when the consumer
    // sleeps.
    CRUCIBLE_INLINE void notify() const noexcept {
        // The compiler keeps the store of the caller before the load.
        __atomic_signal_fence(__ATOMIC_SEQ_CST);
        if (word_.load_acquire() != kRunning) [[unlikely]]
            take_mark_();
    }

    // The consumer marks the word before its last reads, which the fence keeps
    // after the mark.  Complexity: one store and one fence.
    void mark() const noexcept {
        word_.store_release(kPausing);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
    }

    // True while no notifier took the mark: the word holds pausing or sleeping.
    [[nodiscard]] bool is_marked() const noexcept { return word_.load_acquire() != kRunning; }

    // The consumer sleeps, at most for the time of the nap, and gives the end of
    // the sleep.  A word that a notifier took gives refused with no sleep, and the
    // consumer reads its condition again.  The word holds sleeping after a nap that
    // no notifier ended, so the next nap needs no mark.  Complexity: one
    // compare-and-swap, and one futex call.
    [[nodiscard]] CRUCIBLE_COLD NapEnd nap(Nap time) const noexcept {
        bool const is_asleep = word_.cas_acq_rel(kPausing, kSleeping)
                                   .match([](::foundation::core::Unit) noexcept { return true; },
                                          [](::foundation::core::CasRefusal<std::uint32_t> refusal) noexcept {
                                              return refusal.observed == kSleeping;
                                          });
        if (!is_asleep) return NapEnd::refused;
        static_cast<void>(naps_.fetch_add_acq_rel(1U));
        return wait_word_briefly(word_, kSleeping, time);
    }

    // The consumer takes the mark back at the end of its wait, so a later
    // notifier makes one load only.  Complexity: one load, and one store for a
    // marked word.
    void unmark() const noexcept {
        if (is_marked()) word_.store_release(kRunning);
    }

    // The guess of the consumer, which only the consumer reads and writes (guess of a
    // napper).  Complexity: one load, and one store for a guess that changed.
    [[nodiscard]] WaitGuess guess() const noexcept { return guess_.load_acquire(); }
    void keep_guess(WaitGuess guess) const noexcept {
        if (!(guess_.load_acquire() == guess)) guess_.store_release(guess);
    }

    // The futex wakes of the notifiers and the naps of the consumer, modulo 2^32,
    // for a test.
    [[nodiscard]] std::uint32_t count_wakes() const noexcept { return wakes_.load_acquire(); }
    [[nodiscard]] std::uint32_t count_naps() const noexcept { return naps_.load_acquire(); }

private:
    static constexpr std::uint32_t kRunning = 0;
    static constexpr std::uint32_t kPausing = 1;
    static constexpr std::uint32_t kSleeping = 2;

    // Takes the word back to running, and wakes the consumer when it sleeps.
    CRUCIBLE_COLD void take_mark_() const noexcept {
        if (word_.exchange_acq_rel(kRunning) != kSleeping) return;
        wake_word_waiters(word_);
        static_cast<void>(wakes_.fetch_add_acq_rel(1U));
    }

    mutable ::foundation::core::Atomic<std::uint32_t> word_{kRunning};
    mutable ::foundation::core::Atomic<std::uint32_t> wakes_{0U};
    mutable ::foundation::core::Atomic<std::uint32_t> naps_{0U};
    alignas(64) mutable ::foundation::core::Atomic<WaitGuess> guess_{WaitGuess{}};
};

}  // namespace foundation::os
