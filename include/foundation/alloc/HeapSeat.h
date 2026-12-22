#pragma once

// The seat of a heap and the word of the watcher: who can reach the heap of a
// thread that sleeps or ended, and which thread gives its memory back.
//
//   HeapSeat                    the word of one heap that names its user
//   seat.hold_fresh()           the claim of a heap that no thread had
//   seat.try_adopt()            the claim of a heap that the caller took off
//                               the stack of the orphans.  False when a step
//                               has the heap
//   seat.is_held()              true while a running thread has the heap
//   seat.park(now)              gives the heap up before a sleep, and gives a
//                               ParkedHeap
//   parked.wake()               takes the heap back after the sleep, or tells
//                               that a step has it
//   seat.retire(now)            gives the heap up at the end of its thread,
//                               and gives an OrphanedHeap
//   seat.try_purge(duty, now)   a PurgingHeap of an idle heap, for the step of
//                               the watcher
//   purging.finish(duty, now, rest)
//                               the end of the step on the heap
//   seat.is_unsettled(silent)   the second read of a watcher
//   WatcherWord                 the word of the one thread that watches
//   word.try_watch(parked)      a WatchDuty for a thread that sleeps, when no
//                               thread watches
//   word.try_watch_if_wanted()  the same for a thread with no heap
//   word.try_watch_awake()      the same for a thread that is awake and steps
//                               now
//   word.ask_for_watcher(ended) the request of a thread that ends
//   word.go_silent(duty)        ends the duty and gives a SilentWatch
//   word.try_take_back(silent)  the duty again after the second read
//   word.release(duty)          ends the duty of a watcher that has work
//
// Seat
//   A running thread has its heap alone.  A thread that sleeps or ends gives
//   its heap up, and a step of the purge can then take it, empty it and put
//   it back.  One word holds the state, the bit settled, and the epoch of the
//   last change:
//
//     vacant   no thread had the heap     purging  a step has the heap
//     held     a running thread has it    left     somebody came during a step
//     parked   its thread sleeps          orphan   its thread ended
//
//   The bit settled tells that a step emptied the heap since its thread gave
//   it up.
//
// Way back
//   A thread that wakes swaps the word for left.  When the word was parked,
//   the thread stores held and goes on with its heap.  When the word was
//   purging, the thread leaves the heap for good, and its next allocation
//   claims a different one.  So a thread never waits for a step.  A claim of
//   an orphan does the same with one swap.
//   A step puts the heap back with a compare-and-swap from purging.  When it
//   finds left, somebody came for the heap and went away, so the step makes
//   the heap an orphan and its caller pushes it onto the stack.  No thread
//   writes the word between left and that store.
//
// Watcher
//   At most one thread of the process runs the steps, and it is the only one
//   that sleeps with a timer: the watcher.  A thread that parks takes the duty
//   when the word is free or wanted.  A thread with no heap takes it only when
//   the word is wanted.  A thread that ends cannot watch, so it changes free to
//   wanted, and the next thread that parks sees that.
//   A watcher whose steps find nothing goes silent.  It stores free, and then
//   it reads each seat one more time.  When a heap is idle and not settled,
//   the watcher takes the word back from free or from wanted.  Only the word
//   taken tells it that a different thread watches.
//
// Rules of the watcher
//   1. Only the watcher steps, so a step takes the duty.  With two steps at
//      one time, the second one passes over a heap that the first one has.  A
//      block that gets free after the first step read the inbox is then in no
//      step, and the memory stays with no watcher.
//   2. A thread that takes the word tries again when the word changed from
//      free to wanted during its swap.  The word wanted has no watcher, so a
//      thread that gave up there would sleep beside a heap with memory.
//   3. The end of a duty has release order, and the take of a duty has acquire
//      order.  So the next watcher reads each seat as the last one left it.
//      Else it could read purging from a step that ended, and pass over a heap
//      that holds a freed block.
//   4. The swap that starts a step on a heap has acquire order, and the order
//      of the load before it is not enough.  A thread can wake, write its heap
//      and sleep again in one epoch.  Its seat then holds the same word, so the
//      swap can take the second sleep after a load of the first one.
//   5. A watcher that is awake and does not read the word again before its next
//      sleep ends its duty with go_silent and the second read.  A thread that
//      parked during the duty found the word taken, so it counts on the watcher.
//   6. A thread that keeps the duty over a sleep sleeps with a timer, and it
//      steps after the sleep.  The word taken tells each other thread that
//      somebody steps, so with no step the memory of all of them stays.  The
//      thread can park its heap for that sleep, and it always gets the heap
//      back, because no other thread steps.
//
// Fences
//   A thread that parks or ends stores its seat and then reads the word of the
//   watcher.  A watcher that goes silent stores the word and then reads each
//   seat.  Each side has a fence with the sequentially consistent order
//   between its store and its read, so one of the two sees the other.  Without
//   the fences both could read the old value, and the memory of the heap would
//   stay with no watcher.  park, retire and go_silent hold the fences.  Each
//   gives a proof, and the read of the other word takes that proof, so no
//   caller reads before its fence.
//
// Limits
//   A process whose threads never park through a door that publishes the seat,
//   and that has no publish stage, gives nothing back at rest.  A thread that
//   computes with no slow path and no park keeps its free memory.
//
// The programs of test/model/test_model_heap_seat.cpp search the protocol, and
// they weaken each order of this file.  This header is in the layer
// F0_primitives of utils/rule-table.txt.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Id.h>
#include <foundation/core/PackedWord.h>

#include <cstdint>

namespace foundation::alloc {

// The epoch of the purge, which each period of the purge raises by one.  32
// bits at one period for each second last 136 years.
struct SeatEpochTag final {};
using SeatEpoch = ::foundation::core::Id<SeatEpochTag, std::uint32_t>;

// The state of the heap of a seat (the seat).  Zero is the state of a slot of
// the heap table that no claim used.
enum class SeatState : std::uint8_t {
    vacant = 0,
    held = 1,
    parked = 2,
    purging = 3,
    left = 4,
    orphan = 5,
};

// What a step of the purge left in a heap.
enum class SeatRest : std::uint8_t {
    // The step gave back all that the heap can give.
    none,
    // The step spent its bound, and the next step goes on.
    some,
};

// What a thread finds after its sleep (the way back).
enum class [[nodiscard]] SeatReturn : std::uint8_t {
    // The thread has its heap again.
    kept,
    // A step has the heap.  The thread has no heap, and the step makes the
    // heap an orphan.
    lost,
};

// Where a heap is after a step (the way back).
enum class [[nodiscard]] StepEnd : std::uint8_t {
    // The heap is where it was before the step.
    put_back,
    // Somebody came for the heap during the step.  The heap is an orphan, and
    // the caller pushes it onto the stack of its node.
    push_orphan,
};

class HeapSeat;
class WatcherWord;

// The proof that the calling thread gave its heap up before a sleep, with the
// fence after it (the fences).  It is linear and owes its consume: only wake()
// ends it, so no path out of a sleep forgets the heap.  It names its seat, so
// no thread takes the heap of another one back.
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::transfer::not_sendable{}]] ParkedHeap final {
public:
    ParkedHeap(ParkedHeap const&) = delete("a thread parks its heap one time for each sleep");
    ParkedHeap& operator=(ParkedHeap const&) = delete("a thread parks its heap one time for each sleep");
    // A move, so a door of a sleep holds an Option of the proof: a thread with
    // no heap parks none.
    constexpr ParkedHeap(ParkedHeap&&) noexcept = default;
    ParkedHeap& operator=(ParkedHeap&&) = delete("a proof names one heap for its life");
    ~ParkedHeap() = default;

    // Takes the heap back after the sleep (the way back).  Complexity: O(1),
    // one exchange.
    SeatReturn wake() && noexcept;

private:
    friend class HeapSeat;
    constexpr explicit ParkedHeap(HeapSeat& seat) noexcept : seat_{seat} {}

    HeapSeat& seat_;
    // The seal refuses a bit cast, so no bytes build a proof with no park.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The proof that the calling thread gave its heap up at its end, with the
// fence after it (the fences).  Only ask_for_watcher of the word of the
// watcher ends it, so no end of a thread forgets the request.
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::transfer::not_sendable{}]] OrphanedHeap final {
public:
    OrphanedHeap(OrphanedHeap const&) = delete("a thread ends its heap one time");
    OrphanedHeap& operator=(OrphanedHeap const&) = delete("a thread ends its heap one time");
    constexpr OrphanedHeap(OrphanedHeap&&) noexcept = default;
    OrphanedHeap& operator=(OrphanedHeap&&) = delete("a proof ends at the request for a watcher");
    ~OrphanedHeap() = default;

private:
    friend class HeapSeat;
    friend class WatcherWord;
    constexpr OrphanedHeap() noexcept = default;

    // The consume of ask_for_watcher.
    constexpr void ask_() && noexcept {}

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

class WatchDuty;

// The proof that a step of the watcher has an idle heap alone.  It is the one
// route of a step to a heap of a different thread, and only finish() ends it.
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::transfer::not_sendable{}]] PurgingHeap final {
public:
    PurgingHeap(PurgingHeap const&) = delete("one step has the heap: a copy would let two steps reach it");
    PurgingHeap& operator=(PurgingHeap const&) = delete("one step has the heap");
    constexpr PurgingHeap(PurgingHeap&&) noexcept = default;
    PurgingHeap& operator=(PurgingHeap&&) = delete("a proof names one heap for its life");
    ~PurgingHeap() = default;

    // Puts the heap back with the epoch of now (the way back).  The watcher
    // still has its duty.  Complexity: O(1), one compare-and-swap.
    StepEnd finish(WatchDuty const& duty, SeatEpoch now, SeatRest rest) && noexcept;

private:
    friend class HeapSeat;
    constexpr PurgingHeap(HeapSeat& seat, SeatState before) noexcept : seat_{seat}, before_{before} {}

    HeapSeat& seat_;
    // The state before the step: parked or orphan.
    SeatState before_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The duty of the one thread that watches (the watcher).
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::transfer::not_sendable{}]] WatchDuty final {
public:
    WatchDuty(WatchDuty const&) = delete("one thread watches: a copy would give a second watcher");
    WatchDuty& operator=(WatchDuty const&) = delete("one thread watches");
    constexpr WatchDuty(WatchDuty&&) noexcept = default;
    WatchDuty& operator=(WatchDuty&&) = delete("a duty ends at a door of the word of the watcher");
    ~WatchDuty() = default;

private:
    friend class WatcherWord;
    constexpr WatchDuty() noexcept = default;

    // The consume of the doors of the word.
    constexpr void end_() && noexcept {}

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The proof that the calling thread gave its duty up, with the fence after it
// (the fences).  The second read of each seat takes it.
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::transfer::not_sendable{}]] SilentWatch final {
public:
    SilentWatch(SilentWatch const&) = delete("a watcher goes silent one time for each duty");
    SilentWatch& operator=(SilentWatch const&) = delete("a watcher goes silent one time for each duty");
    constexpr SilentWatch(SilentWatch&&) noexcept = default;
    SilentWatch& operator=(SilentWatch&&) = delete("a proof ends at the take back or at the sleep");
    ~SilentWatch() = default;

    // The second read found no heap that is idle and not settled, so the
    // thread sleeps with no timer.
    [[= ::foundation::linear::drop_door{}]] constexpr void sleep_with_no_duty() && noexcept {}

private:
    friend class WatcherWord;
    constexpr SilentWatch() noexcept = default;

    // The consume of try_take_back.
    constexpr void take_back_() && noexcept {}

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The word of one heap that names its user (the seat).
class HeapSeat final {
public:
    // A vacant seat, whose bytes are zero.
    constexpr HeapSeat() noexcept = default;
    HeapSeat(HeapSeat const&) = delete("a seat lives in its heap, where other threads reach it");
    HeapSeat& operator=(HeapSeat const&) = delete("a seat lives in its heap, where other threads reach it");

    // Claims a heap that no thread had, from the slot that the caller built.
    // A seat that is not vacant ends the process.  Complexity: O(1).
    void hold_fresh() noexcept {
        if (state_of_(word_.load_acquire()) != SeatState::vacant) die_not_vacant_();
        word_.store_release(word_of_(SeatState::held));
    }

    // Claims an orphan that the caller took off a stack (the way back).  False
    // when a step has the heap: the step then pushes it onto the stack again,
    // and the caller takes a different heap.  Complexity: O(1), one exchange.
    [[nodiscard]] bool try_adopt() noexcept { return try_come_back_(SeatState::orphan) == SeatReturn::kept; }

    // True while a running thread has the heap.  Only that thread gets an
    // answer that stays true.
    [[nodiscard]] bool is_held() const noexcept { return state_of_(word_.load_acquire()) == SeatState::held; }

    // Gives the heap of the calling thread up before a sleep.  The caller
    // posted its open envelopes, and its cell names the sentinel.  Complexity:
    // O(1), one store and one fence.
    [[nodiscard]] ParkedHeap park(SeatEpoch now) & noexcept {
        give_up_(SeatState::parked, now);
        return ParkedHeap{*this};
    }

    // Gives the heap of the calling thread up at the end of the thread.  The
    // caller then pushes the heap onto the stack of its node.  Complexity:
    // O(1), one store and one fence.
    [[nodiscard]] OrphanedHeap retire(SeatEpoch now) & noexcept {
        give_up_(SeatState::orphan, now);
        return OrphanedHeap{};
    }

    // Takes the heap for a step of the watcher when it is idle since an epoch
    // before now, or gives none.  Complexity: O(1), one load, and one
    // compare-and-swap for an idle heap.
    [[nodiscard]] ::foundation::core::Option<PurgingHeap> try_purge(WatchDuty const& /*duty*/,
                                                                    SeatEpoch now) & noexcept {
        SeatWord const seen = word_.load_acquire();
        SeatState const state = state_of_(seen);
        if (!is_idle_(state) || !(epoch_of_(seen) < now)) return ::foundation::core::none;
        if (word_.cas_acq_rel(seen, word_of_(SeatState::purging)).is_err()) return ::foundation::core::none;
        return ::foundation::core::Option<PurgingHeap>::some(PurgingHeap{*this, state});
    }

    // True when the heap is idle and no step emptied it since its thread gave
    // it up.  A watcher reads it after it gave its duty up (the watcher).
    // Complexity: O(1), one load.
    [[nodiscard]] bool is_unsettled(SilentWatch const& /*silent*/) const noexcept {
        SeatWord const seen = word_.load_acquire();
        return is_idle_(state_of_(seen)) && seen.template get<SettledField>() == 0;
    }

private:
    friend class ParkedHeap;
    friend class PurgingHeap;

    struct StateField final {};
    struct SettledField final {};
    struct UnusedField final {};
    struct EpochField final {};
    using SeatWord = ::foundation::core::PackedWord<
        std::uint64_t, ::foundation::core::BitField<StateField, 8>, ::foundation::core::BitField<SettledField, 8>,
        ::foundation::core::BitField<UnusedField, 16>, ::foundation::core::BitField<EpochField, 32>>;

    // The word of a state with the epoch zero and not settled.
    [[nodiscard]] static constexpr SeatWord word_of_(SeatState state) noexcept {
        return SeatWord{}.template with_fitting<StateField>(static_cast<std::uint8_t>(state));
    }
    [[nodiscard]] static constexpr SeatWord word_of_(SeatState state, SeatEpoch now) noexcept {
        return word_of_(state).template with_fitting<EpochField>(now.raw());
    }
    // Only the doors of this class write the word, so its state is one of the
    // enumerators.
    [[nodiscard]] static constexpr SeatState state_of_(SeatWord word) noexcept {
        return static_cast<SeatState>(word.template get<StateField>());
    }
    [[nodiscard]] static constexpr SeatEpoch epoch_of_(SeatWord word) noexcept {
        return SeatEpoch{word.template get<EpochField>()};
    }
    [[nodiscard]] static constexpr bool is_idle_(SeatState state) noexcept {
        return state == SeatState::parked || state == SeatState::orphan;
    }

    // The store and the fence of a thread that gives its heap up (the fences).
    void give_up_(SeatState state, SeatEpoch now) noexcept {
        word_.store_release(word_of_(state, now));
        ::foundation::core::fence_seq_cst();
    }

    // Comes for a heap whose state is idle or purging (the way back).
    [[nodiscard]] SeatReturn try_come_back_(SeatState idle) noexcept {
        SeatState const before = state_of_(word_.exchange_acq_rel(word_of_(SeatState::left)));
        if (before == idle) {
            word_.store_release(word_of_(SeatState::held));
            return SeatReturn::kept;
        }
        if (before != SeatState::purging) die_not_idle_();
        return SeatReturn::lost;
    }

    // The end of a step (the way back).
    [[nodiscard]] StepEnd put_back_(SeatState before, SeatEpoch now, SeatRest rest) noexcept {
        std::uint8_t const settled = rest == SeatRest::none ? 1 : 0;
        if (word_
                .cas_acq_rel(word_of_(SeatState::purging),
                             word_of_(before, now).template with_fitting<SettledField>(settled))
                .is_ok()) {
            return StepEnd::put_back;
        }
        // The word is left, and no other thread writes it before the push.
        word_.store_release(word_of_(SeatState::orphan, now).template with_fitting<SettledField>(settled));
        return StepEnd::push_orphan;
    }

    [[noreturn]] CRUCIBLE_COLD static void die_not_vacant_() noexcept {
        ::foundation::core::fatal("foundation: a claim of a fresh heap found a seat that a thread already had");
    }
    [[noreturn]] CRUCIBLE_COLD static void die_not_idle_() noexcept {
        ::foundation::core::fatal("foundation: a thread came for a heap that is not idle, so two threads name one "
                                  "heap as theirs");
    }

    ::foundation::core::Atomic<SeatWord> word_{};
};

inline SeatReturn ParkedHeap::wake() && noexcept { return seat_.try_come_back_(SeatState::parked); }

inline StepEnd PurgingHeap::finish(WatchDuty const& /*duty*/, SeatEpoch now, SeatRest rest) && noexcept {
    return seat_.put_back_(before_, now, rest);
}

// The word of the one thread that watches (the watcher).
class WatcherWord final {
public:
    // No thread watches.  The bytes of the word are zero.
    constexpr WatcherWord() noexcept = default;
    WatcherWord(WatcherWord const&) = delete("one word names the watcher of the process");
    WatcherWord& operator=(WatcherWord const&) = delete("one word names the watcher of the process");

    // The duty for a thread that parked its heap, or none while a thread
    // watches.  Complexity: O(1), one load, and at most two compare-and-swaps
    // when the word is not taken.
    [[nodiscard]] ::foundation::core::Option<WatchDuty> try_watch(ParkedHeap const& /*parked*/) noexcept {
        return try_take_();
    }

    // The duty for a thread with no heap, only when the end of a thread asked
    // for a watcher.  Complexity: O(1), one load, and one compare-and-swap when
    // the word is wanted.
    [[nodiscard]] ::foundation::core::Option<WatchDuty> try_watch_if_wanted() noexcept {
        if (word_.load_acquire() != Watch::wanted) return ::foundation::core::none;
        if (word_.cas_acq_rel(Watch::wanted, Watch::taken).is_err()) return ::foundation::core::none;
        return ::foundation::core::Option<WatchDuty>::some(WatchDuty{});
    }

    // The duty for a thread that is awake and steps now, such as the end of a
    // model or a stage with a clock, or none while a different thread watches.
    // That thread then gives the memory back at its steps.  The thread can keep
    // the duty over its sleeps (rule 6 of the watcher).  Else it ends the duty as
    // rule 5 tells.  Complexity: as try_watch.
    [[nodiscard]] ::foundation::core::Option<WatchDuty> try_watch_awake() noexcept { return try_take_(); }

    // Asks for a watcher at the end of a thread, when no thread watches.
    // Complexity: O(1), one load, and one compare-and-swap when the word is
    // free.
    void ask_for_watcher(OrphanedHeap&& ended) noexcept {
        static_cast<OrphanedHeap&&>(ended).ask_();
        if (word_.load_acquire() != Watch::free) return;
        // A word that is not free any more is wanted or taken, and each one is
        // what this thread asks for.
        static_cast<void>(word_.cas_acq_rel(Watch::free, Watch::wanted));
    }

    // Gives the duty up after steps that found nothing.  The caller then reads
    // each seat one more time.  Complexity: O(1), one store and one fence.
    [[nodiscard]] SilentWatch go_silent(WatchDuty&& duty) noexcept {
        release(static_cast<WatchDuty&&>(duty));
        ::foundation::core::fence_seq_cst();
        return SilentWatch{};
    }

    // Takes the duty back after a second read that found an idle heap with
    // memory, or gives none when a different thread watches.  Complexity: as
    // try_watch.
    [[nodiscard]] ::foundation::core::Option<WatchDuty> try_take_back(SilentWatch&& silent) noexcept {
        static_cast<SilentWatch&&>(silent).take_back_();
        return try_take_();
    }

    // Ends the duty of a watcher that has work.  The thread is awake, and it
    // reads the word again when it parks or ends.  A thread that does not read
    // it again calls go_silent (rule 5 of the watcher).  Complexity: O(1), one
    // store.
    void release(WatchDuty&& duty) noexcept {
        static_cast<WatchDuty&&>(duty).end_();
        word_.store_release(Watch::free);
    }

private:
    enum class Watch : std::uint32_t {
        // No thread watches, and no thread asked for a watcher.
        free = 0,
        // A thread that ended asked for a watcher.
        wanted = 1,
        // One thread watches.
        taken = 2,
    };

    // Takes the word from free or from wanted.  The end of a thread changes
    // free to wanted one time, and only a watcher stores free, so a swap that
    // finds the word changed is followed by at most a few others.
    [[nodiscard]] ::foundation::core::Option<WatchDuty> try_take_() noexcept {
        Watch seen = word_.load_acquire();
        while (seen != Watch::taken) {
            bool const is_taken = word_.cas_acq_rel(seen, Watch::taken)
                                      .match([](::foundation::core::Unit) noexcept { return true; },
                                             [&seen](::foundation::core::CasRefusal<Watch> refusal) noexcept {
                                                 seen = refusal.observed;
                                                 return false;
                                             });
            if (is_taken) return ::foundation::core::Option<WatchDuty>::some(WatchDuty{});
        }
        return ::foundation::core::none;
    }

    ::foundation::core::Atomic<Watch> word_{};
};

}  // namespace foundation::alloc
