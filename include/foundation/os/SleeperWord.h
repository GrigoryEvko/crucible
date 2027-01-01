#pragma once

// The word of a park whose condition is the word itself: a state, and one bit
// that says that a thread sleeps until the state ends.
//
//   enum class DoorState : std::uint32_t {
//       closed [[= waited_on{}]],
//       open [[= ends_waits{}]],
//   };
//   SleeperWord<DoorState> word{DoorState::closed};
//
//   wait_until_ended(word, budget, before_sleep)
//                                    the waiter: a spin, and then sleeps, until the
//                                    word holds a state that ends the waits
//                                    (foundation/os/SleeperWait.h)
//   word.sleep_one_time(outbox)      the park of a waiter that runs a spin of its
//                                    own
//   word.sleep_at_most(outbox, time) the same park, which also ends after a time, for a
//                                    waiter that can give its wait up
//   word.change_to<DoorState::open>()
//                                    the changer: stores a state that ends the
//                                    waits, and wakes the threads that sleep
//   word.step_down()                 the changer of a count: takes one off, and
//                                    wakes the threads that sleep at the last one
//   word.swap_from<DoorState::open>(next)
//                                    one of some threads: takes a state where nobody
//                                    sleeps to the next one, or gives the state found
//   word.load_acquire()              the state, with no bit of a sleeper
//
// Protocol
//   A waiter reads the state.  In a state that threads wait on, it sets the bit
//   of the sleepers with a compare-and-swap, and then it sleeps while the word
//   holds that state with the bit.  The kernel reads the word in the lock of its
//   queue of waiters.  A changer takes the state before its change from the same
//   read-modify-write that makes the change.  It wakes the threads only when the
//   bit stood in that state.
//
//   So each step of the two sides is a read-modify-write of one word, and the
//   order of the word decides.  A change before the compare-and-swap makes it
//   fail, and the waiter reads the state again.  A change after it takes the bit
//   and wakes.  A change between the compare-and-swap and the sleep changes the
//   word, so the kernel does not sleep.  No side needs a fence, and a changer
//   with no sleeper makes no system call.
//
//   Each change and each read of a waiter has acquire and release order.  So the
//   writes of a changer before its change reach the waiter that reads the state.
//
// States
//   The type of the state answers one question for each of its values: does a
//   thread wait on it?  An enum answers with an annotation of each enumerator:
//   waited_on{} or ends_waits{}.  An enum with an enumerator that has no answer, or
//   both, fits no word, so a new state cannot come in with no answer.  The numbers of
//   the enumerators are below 32, and each number has one name, so it has one answer.
//   A state of a number, such as a count, is a class with the members
//     raw                        its number, below 2^31, in one public member
//     is_waited_on()             the answer, which depends on the number alone
//   It has no second member with data, because the word keeps the number only.
//   The doors take the answer from the type.  So no thread sleeps in a state that
//   ends the waits, and change_to refuses at compile time a state that a thread
//   waits on, because it takes the bit off the word and the sleepers would stay.  It
//   also refuses a number that no enumerator names, because it has no answer.
//   A thread that owns a state moves the word to its next state with try_take_over(),
//   and that one can be a state that threads wait on.  Its sleepers wake, read the next
//   state and sleep again.
//
// Sleep
//   A thread that sleeps posts the open envelopes of its heap first, so no block
//   of another heap waits in its outbox (foundation/alloc/Outbox.h).  Each sleep
//   takes the proof of that, by value, so no free runs between the two.  A thread
//   with no such proof says why in its place (KeepsOutbox).
//
// Last touch
//   A changer that ends the waits can be the last user of the word for its
//   waiter, which then ends the object of the word.  So the change is the last
//   read of the word by the changer.  The wake that follows names only the
//   address, and it can reach a later word at that address.  Its waiters wake
//   with no cause, and each wait reads its state again.
//
// Sleep in another place
//   A waiter that sleeps on a word of its own, such as the slot of a joiner in the
//   roster of a pool, marks the state with try_mark_from().  Its changer calls
//   change_with_no_wake(), and a true answer tells it to wake the waiter where it
//   sleeps.
//
// Turns
//   Some threads can want one state in turns, such as the write section of a table
//   (crucible/RegistrationSeal.h).  The one that leaves calls change_to(), which wakes each
//   thread that sleeps.  Each of them calls swap_from(), one wins, and the other ones mark
//   the state of the winner and sleep again.  So no wake is lost, and each end of a turn
//   wakes all.  That price is right for turns that are short and rare.
//
// Other protocols
//   A lock that many threads take is no such word.  It wakes one waiter, and that one must
//   leave the bit for the other waiters when it takes the lock
//   (fixy/os/SpinLock.h).  A park whose condition lies in another word needs a
//   fence on both sides (ParkWord and EventCount of fixy/concurrent).  A waiter
//   whose changer wakes nobody naps (NapWord of foundation/os/WakeWord.h).
//
// This header is in the layer F0_doors of utils/rule-table.txt.  The system calls
// are in src/foundation/os/WakeWord.cpp.  Many units include this header through a
// registry of claims and never wait.  So the wait with its spin has a header of its own.

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/StaticText.h>
#include <foundation/os/WordWait.h>
#include <foundation/reflect/Annotation.h>

#include <concepts>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace foundation::os {

// The two answers of an enumerator of a state (the states).
struct waited_on final {};
struct ends_waits final {};

namespace detail {

// The bit of the sleepers (the protocol).
inline constexpr std::uint32_t kSleeperBit = std::uint32_t{1} << 31U;

// The answers of the enumerators of an enum.
struct StateAnswers final {
    // Each enumerator gives exactly one of the two answers.  Its number is below 32, and no
    // second enumerator has it.
    bool is_complete = false;
    // One bit for the number of each state, and of each state that a thread waits on.
    std::uint32_t named_numbers = 0;
    std::uint32_t waited_on_numbers = 0;
};

// Reads the answers of a scoped enum.  Complexity: linear in the enumerators.
template <class State>
[[nodiscard]] consteval StateAnswers read_answers() {
    StateAnswers answers{};
    for (const std::meta::info state : std::meta::enumerators_of(^^State)) {
        bool const has_waiters = ::foundation::reflect::carries_annotation(state, ^^waited_on);
        bool const has_none = ::foundation::reflect::carries_annotation(state, ^^ends_waits);
        std::uint32_t const number = static_cast<std::uint32_t>(std::meta::extract<State>(state));
        if (has_waiters == has_none || number >= 32U) return StateAnswers{};
        std::uint32_t const bit = std::uint32_t{1} << number;
        if ((answers.named_numbers & bit) != 0) return StateAnswers{};
        answers.named_numbers |= bit;
        if (has_waiters) answers.waited_on_numbers |= bit;
    }
    answers.is_complete = true;
    return answers;
}

template <class State>
inline constexpr StateAnswers state_answers = read_answers<State>();

}  // namespace detail

// An enum whose enumerators each say if a thread waits on them (the states).
template <class State>
concept AnsweredStates = std::is_scoped_enum_v<State> && std::same_as<std::underlying_type_t<State>, std::uint32_t>
                      && detail::state_answers<State>.is_complete;

// A state of a number, which answers with a member (the states).  The word keeps the number
// alone, so the class holds no other data.  The answer is a constant for a constant number, so
// it does not depend on an object outside of the state.
template <class State>
concept NumberState = std::is_class_v<State> && std::is_trivially_copyable_v<State>
                   && sizeof(State) == sizeof(std::uint32_t) && requires(State const& state) {
                          requires std::same_as<decltype(State::raw), std::uint32_t>;
                          { state.is_waited_on() } noexcept -> std::same_as<bool>;
                          typename std::bool_constant<State{0U}.is_waited_on()>;
                      };

template <class State>
concept SleeperState = AnsweredStates<State> || NumberState<State>;

// A count that a step makes smaller, down to zero.  A thread waits on each count above zero.
// The concept asks the first counts and the largest one.
template <class State>
concept CountState =
    NumberState<State> && !State{0U}.is_waited_on() && State{1U}.is_waited_on() && State{2U}.is_waited_on()
    && State{3U}.is_waited_on() && State{detail::kSleeperBit - 1U}.is_waited_on();

namespace detail {

template <SleeperState State>
[[nodiscard]] constexpr std::uint32_t number_of(State state) noexcept {
    if constexpr (NumberState<State>) {
        return state.raw;
    } else {
        return static_cast<std::uint32_t>(state);
    }
}

// True when the type has the state: an enumerator has its number, or the number of a number
// state leaves the bit of the sleepers free.
template <SleeperState State>
[[nodiscard]] constexpr bool is_state(State state) noexcept {
    std::uint32_t const number = detail::number_of(state);
    if constexpr (NumberState<State>) {
        return (number & kSleeperBit) == 0;
    } else {
        return number < 32U && ((state_answers<State>.named_numbers >> number) & 1U) != 0;
    }
}

// The number of a state that goes into the word.  A state that the type does not have ends the
// process.  Each door with a constant state asks at compile time, and the check then folds.
template <SleeperState State>
[[nodiscard]] constexpr std::uint32_t raw_of_state(State state) noexcept {
    CRUCIBLE_FATAL_INVARIANT(detail::is_state(state));
    return detail::number_of(state);
}

// Each number came from raw_of_state, so an enum gets back one of its enumerators.
template <SleeperState State>
[[nodiscard]] constexpr State state_of_raw(std::uint32_t raw) noexcept {
    return State{raw};
}

template <SleeperState State>
[[nodiscard]] constexpr bool is_waited_on(State state) noexcept {
    if constexpr (NumberState<State>) {
        return state.is_waited_on();
    } else {
        return ((state_answers<State>.waited_on_numbers >> static_cast<std::uint32_t>(state)) & 1U) != 0;
    }
}

}  // namespace detail

// A constant that is a state of its type, such as an enumerator and no other number.
template <auto kState>
concept KnownState = SleeperState<std::remove_cvref_t<decltype(kState)>> && detail::is_state(kState);

// A state that ends the waits, and one that a thread waits on, as constants.
template <auto kState>
concept EndsWaits = KnownState<kState> && !detail::is_waited_on(kState);
template <auto kState>
concept IsWaitedOn = KnownState<kState> && detail::is_waited_on(kState);

// The reason why a thread sleeps with open envelopes in its outbox (the sleep).
struct KeepsOutbox final {
    ::foundation::core::StaticText reason;
};

// What a thread did with its outbox before its sleep.
template <class Outbox>
concept OutboxAnswer = std::same_as<Outbox, ::foundation::alloc::OutboxFlushed> || std::same_as<Outbox, KeepsOutbox>;

// The word (the protocol).  It does not copy or move, because the kernel keys its
// waiters by its address.
template <SleeperState State>
class SleeperWord final : ::foundation::Pinned<SleeperWord<State>> {
public:
    using state_type = State;

    constexpr explicit SleeperWord(State first) noexcept : word_{detail::raw_of_state(first)} {}

    // The word of a number state starts in the state of its zero bytes.
    constexpr SleeperWord() noexcept
        requires NumberState<State>
    = default;

    // The state, with acquire order.
    [[nodiscard]] State load_acquire() const noexcept {
        return detail::state_of_raw<State>(word_.load_acquire() & ~detail::kSleeperBit);
    }

    // True when the word holds a state that ends the waits, with acquire order.
    [[nodiscard]] bool has_ended() const noexcept { return !detail::is_waited_on(load_acquire()); }

    // True when the word holds the state, which ends the waits, with acquire order.  No
    // bit stands beside a state of change_to, so the read is one compare.  The bit stays at
    // the zero of a count that a waiter marked, so a waiter of a count asks has_ended().
    template <State kEnd>
        requires EndsWaits<kEnd> && (!CountState<State>)
    [[nodiscard]] bool holds() const noexcept {
        return word_.load_acquire() == detail::raw_of_state(kEnd);
    }

    // True when a waiter marked the state, with acquire order: it sleeps, or it is about
    // to.  A changer reads it for a test only, because its change gives the same answer.
    [[nodiscard]] bool is_marked() const noexcept { return (word_.load_acquire() & detail::kSleeperBit) != 0; }

    // The changer: stores a state that ends the waits, and wakes each thread that sleeps
    // (the last touch).  Complexity: one exchange, and one system call only for a marked
    // state.
    template <State kNext>
        requires EndsWaits<kNext>
    void change_to() noexcept {
        WakeAddress const address = address_of_word(word_);
        if (change_with_no_wake<kNext>()) [[unlikely]]
            wake_waiters_at(address);
    }

    // The changer of a waiter that sleeps in another place: true when the waiter marked
    // the state, and the changer then wakes it where it sleeps.  Complexity: one exchange.
    template <State kNext>
        requires EndsWaits<kNext>
    [[nodiscard]] bool change_with_no_wake() noexcept {
        return (word_.exchange_acq_rel(detail::raw_of_state(kNext)) & detail::kSleeperBit) != 0;
    }

    // The changer of a count: takes one off, and gives the count before the step.  The
    // step to zero ends the waits and wakes each thread that sleeps (the last touch).
    // Complexity: one subtraction, and one system call only for a marked count at its last
    // step.
    [[nodiscard]] State step_down() noexcept
        requires CountState<State>
    {
        WakeAddress const address = address_of_word(word_);
        std::uint32_t const before = word_.fetch_sub_acq_rel(1U);
        if (before == (detail::kSleeperBit | 1U)) [[unlikely]]
            wake_waiters_at(address);
        return detail::state_of_raw<State>(before & ~detail::kSleeperBit);
    }

    // Moves the word from the state kSeen, which ends the waits, to a different one, and gives
    // the state that the word held: kSeen when the move took place, and each other state when
    // it did not.  No bit stands beside kSeen, so nobody sleeps there and one compare-and-swap
    // decides.  Threads that want one state in turns call it, such as the writers of a table
    // (the turns).  Complexity: one compare-and-swap.
    template <State kSeen>
        requires EndsWaits<kSeen> && (!CountState<State>)
    [[nodiscard]] State swap_from(State next) noexcept {
        return word_.cas_acq_rel(detail::raw_of_state(kSeen), detail::raw_of_state(next))
            .match([](::foundation::core::Unit) noexcept { return kSeen; },
                   [](::foundation::core::CasRefusal<std::uint32_t> refusal) noexcept {
                       return detail::state_of_raw<State>(refusal.observed & ~detail::kSleeperBit);
                   });
    }

    // Moves the word from the state that a thread saw to a different one, and gives false
    // when the word changed since.  The bit of the sleepers goes with the old state, so the
    // caller wakes them, and each one reads the next state.  In a child of a fork, the sleepers
    // of the parent do not exist, and the wake finds nobody.  Complexity: one compare-and-swap,
    // one more for a word that holds a different number, and one system call only for a marked
    // state.
    [[nodiscard]] bool try_take_over(State seen, State next) noexcept {
        std::uint32_t const raw = detail::raw_of_state(seen);
        std::uint32_t const raw_next = detail::raw_of_state(next);
        WakeAddress const address = address_of_word(word_);
        if (word_.cas_acq_rel(raw, raw_next).is_ok()) return true;
        if (word_.cas_acq_rel(raw | detail::kSleeperBit, raw_next).is_err()) return false;
        wake_waiters_at(address);
        return true;
    }

    // Stores the state for the next use of the word.  The caller is the one thread that
    // uses the word, so no thread waits on it.
    void restart(State first) noexcept { word_.store_release(detail::raw_of_state(first)); }

    // The waiter of a word that most often holds the state kGuess: marks the state, and gives
    // false when the state ended the waits, with acquire order.  The guess takes the place of
    // a load before the compare-and-swap.  Complexity: one compare-and-swap, and one more for
    // each change of another thread.
    template <State kGuess>
        requires IsWaitedOn<kGuess>
    [[nodiscard]] bool try_mark_from() noexcept {
        return marked_word_(detail::raw_of_state(kGuess)).is_some();
    }

    // The park of a waiter: marks the state and sleeps until a wake, a change of the word
    // or a signal.  It returns at once in a state that ends the waits.  The caller reads the
    // state again.  Complexity: one compare-and-swap and one system call.
    template <OutboxAnswer Outbox>
    void sleep_one_time(Outbox /*outbox*/) noexcept {
        for (std::uint32_t const marked : marked_word_(word_.load_acquire()))
            wait_word_while(word_, marked);
    }

    // The same park, which also ends after the time.  A change can come right after the end
    // of the time.  So a waiter that gives its wait up moves the word with try_take_over()
    // first, and a refusal tells it that the change came.  Complexity: that of
    // sleep_one_time().
    template <OutboxAnswer Outbox>
    [[nodiscard]] NapEnd sleep_at_most(Outbox /*outbox*/, SleepMilliseconds time) noexcept {
        for (std::uint32_t const marked : marked_word_(word_.load_acquire()))
            return wait_word_at_most(word_, marked, time);
        return NapEnd::ended_early;
    }

private:
    // The word after the mark of this waiter, or none in a state that ends the waits.  The
    // first compare-and-swap expects the number seen.
    [[nodiscard]] ::foundation::core::Option<std::uint32_t> marked_word_(std::uint32_t seen) noexcept {
        for (;;) {
            if (!detail::is_waited_on(detail::state_of_raw<State>(seen & ~detail::kSleeperBit)))
                return ::foundation::core::none;
            std::uint32_t const marked = seen | detail::kSleeperBit;
            if (seen == marked) return ::foundation::core::some(marked);
            bool const is_mine = word_.cas_acq_rel(seen, marked)
                                     .match([](::foundation::core::Unit) noexcept { return true; },
                                            [&seen](::foundation::core::CasRefusal<std::uint32_t> refusal) noexcept {
                                                seen = refusal.observed;
                                                return false;
                                            });
            if (is_mine) return ::foundation::core::some(marked);
        }
    }

    ::foundation::core::Atomic<std::uint32_t> word_{0U};
};

}  // namespace foundation::os
