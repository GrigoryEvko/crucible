#pragma once

// The futex door: a wait on a word with an optional deadline, and a wake of
// one waiter or of each waiter of the word (futex(2)).
//
// Word
//   The word is a foundation::core::Atomic<std::uint32_t>, which holds the
//   32-bit word that the kernel reads.  The door gives the kernel the address
//   of the cell, and the checks of src/fixy/os/Futex.cpp hold its layout: the
//   cell is the word, with the alignment of the word.  The word is private to
//   the process, so the kernel keys its waiters by the address in the
//   process.
//
// Wait
//   wait() sleeps while the word holds expected, until a wake on the word, a
//   handler of a signal, or the deadline.  The kernel reads the word in the
//   lock of its queue of waiters, so a wake after a change of the word is not
//   lost.  The Result tells how the wait ended:
//     woken            The kernel ended the wait with no error: a wake, or no
//                      cause.  The caller reads the word again.
//     word_changed     The word did not hold expected when the wait began.
//     interrupted      A handler of a signal ran.
//     deadline_passed  The monotonic clock passed the deadline.
//   Each other answer of the kernel is an Errno.
//
//   wait() takes a word that is not const, although it writes no word.  Its thread enters
//   the queue of the word, and a wake that changes no value ends the wait.  So a holder of
//   a const word sees only what a write shows, and the gate of independent bodies passes
//   it (rule 13 of foundation/Closure.h).
//
// Wake
//   wake_one() wakes at most one waiter of the word, and wake_all() each
//   waiter.  Each gives the number of the waiters that it woke.
//
// Wake at an address
//   A waker whose word can end before its wake, such as a word in the frame of
//   the thread that waits, takes the address of the word while the
//   word lives (address_of_word), writes the word, and then wakes at that
//   address (wake_one_at, wake_all_at).  The waiter can free the word as soon as
//   it reads the write, so the wake reads no field of an object.  The kernel
//   keys a waiter of a private futex by the address in the process, and a
//   wake reads no memory there, so a wake at the address of an ended or
//   unmapped word wakes nobody and gives no error.  A later word at the same
//   address can take a wake with no cause, which each wait of the door reads
//   as woken.
//
// State word
//   A protocol whose word holds a few states, such as closed, open and
//   parked, keeps them in a StateWord<State>: the futex word of a scoped enum
//   whose base is std::uint32_t.  Each door of the state word reads and
//   writes a State, so no number that names no state reaches the word, and
//   the wait and the wake of the namespace detail take the state word and a
//   State.
//
// Deadline
//   A deadline is an absolute time of CLOCK_MONOTONIC.  Deadline::after reads
//   the monotonic clock through a reader of fixy/os/Time.h, whose mint holds
//   the gate of a clock read, and adds a bound.  Deadline::from_now does the
//   same with no reader, for a source file of the base: a read through the
//   reader compiles the checks of a reading into the file.  A caller that
//   waits again after interrupted keeps the same deadline, so a signal does
//   not make the wait longer.
//
// Gate
//   A wait blocks the thread, and a wake serves the waiters of a blocking
//   protocol.  Each operation takes a context that owns Effect::Block and
//   whose row admits the row of the futex call, Block and Nondet, so a
//   foreground context touches no futex word.  The door mints the key of the
//   call from that context (mint_grant_key of fixy/os/GrantKey.h), and the
//   operations of the namespace detail take the key.  The bare blocking lock
//   of fixy/os/SpinLock.h calls them with the key that its gate door minted.
//
// Sanitizers
//   The door has one code path in each build.  In a build with
//   ThreadSanitizer, the raw system call primitive tells the sanitizer of
//   each futex call (the sanitizers of foundation/os/Syscall.h).

#include <fixy/atoms/Syscall.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/GrantKey.h>
#include <foundation/ByteSeal.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Id.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::futex {

namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace os = ::foundation::os;

// The word of a futex (the word).
using FutexWord = core::Atomic<std::uint32_t>;

// How a wait ended (the wait).
enum class WaitEnd : std::uint8_t {
    woken,
    word_changed,
    interrupted,
    deadline_passed,
};

// A reader of the monotonic clock of fixy/os/Time.h: its read gives a
// reading of CLOCK_MONOTONIC, the clock of a deadline.  The read takes the
// bare tag of Nondet.
template <typename Clock>
concept MonotonicClockReader = std::same_as<typename Clock::result_type, MonotonicClockBytes<std::uint64_t>>
                            && requires(Clock const& clock, eff::cap::Nondet nondet) {
                                   {
                                       clock.read(nondet)
                                   } -> std::same_as<core::Result<MonotonicClockBytes<std::uint64_t>, os::Errno>>;
                               };

namespace detail {

// The time of CLOCK_MONOTONIC bound_nanos after now, or none when the kernel
// gives no time (the deadline).
[[nodiscard]] core::Option<std::uint64_t> nanoseconds_after_now_(std::uint64_t bound_nanos) noexcept;

}  // namespace detail

// An absolute time of CLOCK_MONOTONIC, in nanoseconds (the deadline).
class Deadline final {
public:
    // The time bound_nanos after a read of clock, as a Result<Deadline,
    // os::Errno>.  A sum past the last time of the clock gives the last time.
    // A read that fails gives its error number.  The read takes the bare tag
    // of Nondet.  The return type is deduced, because the class is complete
    // only in the body.
    template <MonotonicClockReader Clock>
    [[nodiscard]] static auto after(Clock const& clock, eff::cap::Nondet nondet, std::uint64_t bound_nanos) noexcept {
        using Answer = core::Result<Deadline, os::Errno>;
        return clock.read(nondet).match(
            [bound_nanos](MonotonicClockBytes<std::uint64_t> reading) noexcept -> Answer {
                std::uint64_t end = 0;
                if (__builtin_add_overflow(reading.peek(), bound_nanos, &end)) {
                    end = kLastTime;
                }
                return Answer{Deadline{end}};
            },
            [](os::Errno error) noexcept -> Answer { return Answer{core::err(error)}; });
    }

    // The time bound_nanos after now, as an Option<Deadline>, or none when the
    // kernel gives no time.  A sum past the last time of the clock gives the
    // last time.  The function is a template, so the compiler deduces the
    // return type at a call, where the class is complete.
    template <std::same_as<eff::cap::Nondet> Nondet>
    [[nodiscard]] static auto from_now(Nondet /*nondet*/, std::uint64_t bound_nanos) noexcept {
        return detail::nanoseconds_after_now_(bound_nanos).map([](std::uint64_t end) noexcept {
            return Deadline{end};
        });
    }

    [[nodiscard]] constexpr std::uint64_t nanoseconds() const noexcept { return nanoseconds_; }

    // The time from now to the deadline.  It is zero for a deadline that passed,
    // and also when the kernel gives no time.
    [[nodiscard]] core::Quantity<core::unit::Nanosecond, std::uint64_t>
    time_left(eff::cap::Nondet /*nondet*/) const noexcept {
        std::uint64_t const now = detail::nanoseconds_after_now_(0).value_or(kLastTime);
        return core::Quantity<core::unit::Nanosecond, std::uint64_t>{now < nanoseconds_ ? nanoseconds_ - now : 0};
    }

private:
    static constexpr std::uint64_t kLastTime = ~std::uint64_t{0};

    explicit constexpr Deadline(std::uint64_t nanoseconds) noexcept : nanoseconds_{nanoseconds} {}

    std::uint64_t nanoseconds_ = 0;
    // No byte route builds a deadline, so each deadline comes from a read of
    // the clock.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The key of each futex call (fixy/os/GrantKey.h).
using FutexKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::futex>;

// A context that may wait on a futex word or wake its waiters: one that owns
// Effect::Block, and whose row admits the row of the futex call, so the door
// mints the key from it (the gate).
template <typename Ctx>
concept CtxMayUseFutex = eff::CtxOwnsCapability<Ctx, eff::Effect::Block>
                      && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::futex, Ctx>;

namespace detail {

// The count of a wake of each waiter: the largest count that the kernel
// reads, INT_MAX.
inline constexpr std::uint32_t kAllWaiters = 0x7FFFFFFFU;

// The operations of the door with no gate.  The key of the call is the proof
// of the gate of the caller, as the gate of the blocking lock of
// fixy/os/SpinLock.h gives it.
[[nodiscard]] core::Result<WaitEnd, os::Errno> wait_on(FutexKey key, FutexWord& word, std::uint32_t expected,
                                                       core::Option<Deadline> deadline) noexcept;

[[nodiscard]] core::Result<std::uint32_t, os::Errno> wake_waiters(FutexKey key, FutexWord const& word,
                                                                  std::uint32_t count) noexcept;

}  // namespace detail

struct WordAddressTag final {};

// The address of a futex word in the process, which a wake can name after the
// word ends (the wake at an address).
using WordAddress = core::Id<WordAddressTag, std::uint64_t>;

// The address of a live futex word (the wake at an address).
[[nodiscard]] inline WordAddress address_of_word(FutexWord const& word) noexcept {
    return WordAddress{__builtin_bit_cast(std::uint64_t, __builtin_addressof(word))};
}

namespace detail {

// Wakes at most count waiters of the word at address, and gives the number
// that it woke (the wake at an address).
[[nodiscard]] core::Result<std::uint32_t, os::Errno> wake_at(FutexKey key, WordAddress address,
                                                             std::uint32_t count) noexcept;

}  // namespace detail

// A state of a state word: a scoped enum whose base is the 32-bit word that
// the kernel reads (the state word).
template <class State>
concept FutexState = std::is_scoped_enum_v<State> && std::same_as<std::underlying_type_t<State>, std::uint32_t>;

template <FutexState State>
class StateWord;

namespace detail {

// The wait and the wake of a state word, as wait_on and wake_waiters of its
// futex word.
template <FutexState State>
[[nodiscard]] core::Result<WaitEnd, os::Errno> wait_on(FutexKey key, StateWord<State>& word, State expected,
                                                       core::Option<Deadline> deadline) noexcept;

template <FutexState State>
[[nodiscard]] core::Result<std::uint32_t, os::Errno> wake_waiters(FutexKey key, StateWord<State> const& word,
                                                                  std::uint32_t count) noexcept;

}  // namespace detail

// The address of a live state word (the wake at an address).
template <FutexState State>
[[nodiscard]] WordAddress address_of_word(StateWord<State> const& word) noexcept;

// The futex word of the states of a protocol (the state word).  Only a State
// reaches the word, so each read gives a State back with no check.  The word
// does not copy and does not move, because the kernel keys its waiters by its
// address.
template <FutexState State>
class StateWord final {
public:
    constexpr explicit StateWord(State initial) noexcept : word_{raw_(initial)} {}

    StateWord(StateWord const&) = delete("the kernel keys the waiters of a state word by its address");
    StateWord& operator=(StateWord const&) = delete("the kernel keys the waiters of a state word by its address");
    ~StateWord() = default;

    [[nodiscard]] State load_acquire() const noexcept { return state_(word_.load_acquire()); }

    void store_release(State state) noexcept { word_.store_release(raw_(state)); }

    // Stores state, and gives the state before it.
    [[nodiscard]] State exchange_acq_rel(State state) noexcept { return state_(word_.exchange_acq_rel(raw_(state))); }

    // Moves the word from one state to another, and gives true when the word
    // held from.  A failure reads the word with acquire order.
    [[nodiscard]] bool try_move_acq_rel(State from, State to) noexcept {
        return word_.cas_acq_rel(raw_(from), raw_(to)).is_ok();
    }

private:
    [[nodiscard]] static constexpr std::uint32_t raw_(State state) noexcept {
        return static_cast<std::uint32_t>(state);
    }
    // Each value of the word came from raw_ of a State.
    [[nodiscard]] static constexpr State state_(std::uint32_t raw) noexcept { return static_cast<State>(raw); }

    template <FutexState Of>
    friend auto detail::wait_on(FutexKey key, StateWord<Of>& word, Of expected,
                                core::Option<Deadline> deadline) noexcept -> core::Result<WaitEnd, os::Errno>;
    template <FutexState Of>
    friend auto detail::wake_waiters(FutexKey key, StateWord<Of> const& word, std::uint32_t count) noexcept
        -> core::Result<std::uint32_t, os::Errno>;
    template <FutexState Of>
    friend auto address_of_word(StateWord<Of> const& word) noexcept -> WordAddress;

    FutexWord word_;
};

namespace detail {

template <FutexState State>
[[nodiscard]] core::Result<WaitEnd, os::Errno> wait_on(FutexKey key, StateWord<State>& word, State expected,
                                                       core::Option<Deadline> deadline) noexcept {
    return wait_on(key, word.word_, StateWord<State>::raw_(expected), std::move(deadline));
}

template <FutexState State>
[[nodiscard]] core::Result<std::uint32_t, os::Errno> wake_waiters(FutexKey key, StateWord<State> const& word,
                                                                  std::uint32_t count) noexcept {
    return wake_waiters(key, word.word_, count);
}

}  // namespace detail

template <FutexState State>
[[nodiscard]] WordAddress address_of_word(StateWord<State> const& word) noexcept {
    return address_of_word(word.word_);
}

// Sleeps while word holds expected, until a wake, a handler of a signal or
// deadline (the wait).
template <typename Ctx>
    requires CtxMayUseFutex<Ctx>
[[nodiscard]] core::Result<WaitEnd, os::Errno> wait(Ctx const& ctx, FutexWord& word, std::uint32_t expected,
                                                    core::Option<Deadline> deadline = core::none) noexcept {
    return detail::wait_on(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx), word, expected,
                           std::move(deadline));
}

// Wakes at most one waiter of word, and gives the number that it woke.
template <typename Ctx>
    requires CtxMayUseFutex<Ctx>
[[nodiscard]] core::Result<std::uint32_t, os::Errno> wake_one(Ctx const& ctx, FutexWord const& word) noexcept {
    return detail::wake_waiters(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx), word, 1);
}

// Wakes each waiter of word, and gives the number that it woke.
template <typename Ctx>
    requires CtxMayUseFutex<Ctx>
[[nodiscard]] core::Result<std::uint32_t, os::Errno> wake_all(Ctx const& ctx, FutexWord const& word) noexcept {
    return detail::wake_waiters(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx), word,
                                detail::kAllWaiters);
}

// Wakes at most one waiter of the word at address, and gives the number that
// it woke (the wake at an address).
template <typename Ctx>
    requires CtxMayUseFutex<Ctx>
[[nodiscard]] core::Result<std::uint32_t, os::Errno> wake_one_at(Ctx const& ctx, WordAddress address) noexcept {
    return detail::wake_at(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx), address, 1);
}

// Wakes each waiter of the word at address, and gives the number that it woke
// (the wake at an address).
template <typename Ctx>
    requires CtxMayUseFutex<Ctx>
[[nodiscard]] core::Result<std::uint32_t, os::Errno> wake_all_at(Ctx const& ctx, WordAddress address) noexcept {
    return detail::wake_at(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx), address,
                           detail::kAllWaiters);
}

}  // namespace fixy::futex
