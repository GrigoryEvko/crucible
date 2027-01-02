#pragma once

// The mark of the place that an mremap(2) with MREMAP_FIXED is about to take.  After a
// refusal, it tells whether the place still has the map of its owner.
//
//   PlaceMark{owner, first}   the mark of the place at the address first
//     mark.write()            writes the word of the mark into the place
//     mark.erase()            writes zero over the word
//     mark.is_there()         whether the map at the place holds the word
//
// Why
//   The kernel ends the old map of the place before its last checks, so a refused move can
//   leave no map there.  Up to Linux 6.16 that holds for a source of several mappings and
//   for a limit of the address space.  In each version it holds for a refused count of
//   committed memory and for a kernel with no memory.  Another thread can then map memory
//   at the place before the caller reads the error.  An unmap of the place would end that
//   foreign map, and a write to it would change foreign memory.
//
// Word
//   The kernel does not tell the map of the owner from a foreign one.  So the owner writes
//   a word of 32 bits into the first page of the place before the call, and only its own map
//   holds the word.  The word is no zero, which a fresh foreign map holds.  It mixes the
//   address of the owner with the one of the place, so two owners write different words.
//   The first page needs read and write access, and the write costs one page fault.
//
// Question
//   A read of a hole would end the process.  So is_there() calls futex(2) with
//   FUTEX_WAIT_BITSET on the word and a deadline at the start of the clock.  The kernel first
//   compares the word, and the deadline is past, so the call never sleeps.  Its answer tells
//   the case:
//     - etimedout   The word is there, so the place kept its map
//     - eagain      A different word is there, so the map is a foreign one
//     - efault      No map is there, or one with no access
//     - eintr       A signal came first, and the call asks again
//
// Threads
//   The thread that moves the map writes the mark and asks for it.  No other thread uses the
//   place while the map of the owner is there.

#include <cstdint>

namespace foundation::os {

class Reservation;

class PlaceMark final {
public:
    // The mark of the place whose first byte is at first, for the reservation that takes it.
    PlaceMark(Reservation const& owner, std::uintptr_t first) noexcept;

    // Writes the word into the first bytes of the place, which the caller mapped for writes.
    void write() const noexcept;
    // The same bytes read zero after it.  The place still has the map of its owner.
    void erase() const noexcept;

    // True when the word is at the place.  Complexity: one system call.
    [[nodiscard]] bool is_there() const noexcept;

private:
    std::uintptr_t first_ = 0;
    std::uint32_t word_ = 0;
    std::uint32_t padding_ = 0;
};

}  // namespace foundation::os
