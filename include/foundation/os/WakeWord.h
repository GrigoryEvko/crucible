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
// answer ends the process.  Complexity: one futex call.
void wait_word_while(::foundation::core::Atomic<std::uint32_t> const& word, std::uint32_t value) noexcept;

// Wakes each thread that waits on the word, after the store of the caller
// (the word waits).  Complexity: one futex call.
void wake_word_waiters(::foundation::core::Atomic<std::uint32_t> const& word) noexcept;

}  // namespace foundation::os
