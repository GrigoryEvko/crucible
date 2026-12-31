#pragma once

// The raw wait and the raw wake of a word of the process, for a waiter of the base with
// no context.
//
//   wait_word_while(word, value)   sleeps while the word holds the value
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
