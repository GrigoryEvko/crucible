#pragma once

// The raw wait and the raw wake of a word of the process, for a waiter of the base with
// no context.
//
//   wait_word_while(word, value)   sleeps while the word holds the value
//   wait_word_at_most(word, value, time)
//                                  the same sleep, which also ends after a time, and
//                                  which tells if its time passed (NapEnd)
//   wake_word_waiters(word)        wakes each thread that waits on the word
//   wake_waiters_at(address)       the same wake for a word that can end before it
//   address_of_word(word)          the address that such a wake names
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
// Which door
//   A word whose own state is the condition of the wait takes the doors of
//   SleeperWord (foundation/os/SleeperWord.h), which hold the mark of the
//   sleepers.  A caller of these raw doors shows its own reason.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  The bodies are in
// src/foundation/os/WakeWord.cpp.

#include <foundation/core/Atomic.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>

#include <cstdint>

namespace foundation::os {

// Sleeps while the word holds the value, until a wake of the word or a
// signal, and returns at once when the word holds another value (the word
// waits).  The caller reads the word again after each return.  The word
// belongs to the process, so the kernel gives no other error, and another
// answer ends the process.  The word is not const, because its thread enters the queue of
// the word and a wake that changes no value ends the sleep.  So the holder of a const word
// sees only what a write shows.  Complexity: one futex call.
void wait_word_while(::foundation::core::Atomic<std::uint32_t>& word, std::uint32_t value) noexcept;

// The end of a sleep on a word that has a time: this one, or a nap of
// foundation/os/WakeWord.h.
enum class NapEnd : std::uint8_t {
    // The whole time of the nap passed.
    time_passed,
    // A wake, a signal or a word that held another value ended the sleep before its time.
    ended_early,
    // A notifier took the mark of a NapWord before the nap, so no sleep began.
    refused,
};

// The milliseconds after which a thread ends its own sleep, from one up to one hour.
using SleepMilliseconds = ::foundation::core::Ranged<1, 3600000>;

// Sleeps while the word holds the value, as wait_word_while does, and at most for the
// time.  A thread that nobody needs for a long time takes it, such as a parked thread
// that then ends.  A wait that a late notifier can miss takes a nap, which is short.
// Complexity: one futex call.
[[nodiscard]] NapEnd wait_word_at_most(::foundation::core::Atomic<std::uint32_t>& word, std::uint32_t value,
                                       SleepMilliseconds time) noexcept;

// The address of a word in the process, which a wake can name after the word ends.
struct WakeAddressTag final {};
using WakeAddress = ::foundation::core::Id<WakeAddressTag, std::uint64_t>;

[[nodiscard]] inline WakeAddress address_of_word(::foundation::core::Atomic<std::uint32_t> const& word) noexcept {
    return WakeAddress{__builtin_bit_cast(std::uint64_t, __builtin_addressof(word))};
}

// Wakes each thread that waits on the word at the address.  The kernel reads no
// memory there, so the word can be gone: a waiter can end it as soon as it reads the
// change of the caller.  A later word at the address then gets a wake with no cause
// (the word waits).  A wake that the kernel refuses ends the process, because a waiter
// could sleep for ever.  One refusal is no defect: a mutex with priority inheritance can
// have the address of an ended word, and the kernel refuses a plain wake there.
// Complexity: one futex call.
void wake_waiters_at(WakeAddress address) noexcept;

// Wakes each thread that waits on the word, after the store of the caller
// (the word waits).  Complexity: one futex call.
inline void wake_word_waiters(::foundation::core::Atomic<std::uint32_t> const& word) noexcept {
    wake_waiters_at(address_of_word(word));
}

}  // namespace foundation::os
