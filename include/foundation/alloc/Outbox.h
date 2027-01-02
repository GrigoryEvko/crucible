#pragma once

// The flush of the outbox of the heap of the calling thread, and its proof
// (the remote free of foundation/alloc/HeapState.h).
//
//   flush_thread_outbox(alloc)
//                           posts each open envelope of the outbox of the heap
//                           of the calling thread to its owner, with the
//                           allocation capability, and gives an OutboxFlushed
//   OutboxFlushed           the proof that the outbox of the calling thread
//                           held no open envelope at the end of the flush
//
// Open envelopes
//   A free of a block of another heap writes the address into an open
//   envelope of the outbox of the freeing heap.  An envelope stays open until
//   a later event posts it, also when the free fills it: the next free of its
//   key, a free of another key in its slot, or a flush.  A thread that parks,
//   ends or frees no more blocks of those keys keeps up to 64 envelopes, so
//   up to 61 blocks each, away from their owner heaps.  So a thread flushes
//   its outbox before it parks, before it sleeps in the join of a thread, at a
//   task boundary of a pool, and at the end of each batch of items of a
//   pipeline stage.
//
// Cost
//   The heap counts its open envelopes, so a flush with none open is one call,
//   the read of the cell of the thread, one load, and the read of the purge epoch.
//   A flush with open envelopes posts each one with one exchange.  A thread on the
//   sentinel heap holds no envelope.
//   The first flush after a flip of the epoch also runs one slice of the page step
//   of the heap, which calls the kernel at most one time (the page steps of
//   foundation/alloc/HeapState.h).  The purger of the process flips the epoch once
//   for each decay time.
//
// Waits
//   A flush takes no Locked (foundation/Locked.h) and sleeps on no word of another
//   thread.  It can wait for three things: a visit of the purger to this heap, a call
//   of the purger for a box of this heap, and the repair that another thread makes
//   in the child of a fork.  The thread that makes one of them runs code of the heap and
//   calls of the kernel.  It waits for no lock and for no code of a caller, so each
//   of the three ends with no help of the thread that flushes.  So a wait of any door
//   can flush before it sleeps, also while its thread holds a lock.
//   This holds as long as no code that a flush or the purger reaches takes a Locked,
//   because a thread that waits for a Locked flushes.
//
// Capability
//   A flush gives the blocks of other heaps back to their owners, so it is an
//   allocation door: it takes the allocation capability, as the claim of a
//   heap does, and each flush shows the word Alloc at its call site.  A park
//   door that flushes takes the tag from its context, or from the pool that
//   took it from the context of its mint.
//
// Proof
//   An OutboxFlushed has no copy and no move, and only the body of the flush
//   makes one.  So a door that takes one by value, such as the park of a pool
//   seat, gets it from a call of the flush in its argument list, and no free
//   runs between the flush and the door.
//
// This header is in the layer F0_primitives of utils/rule-table.txt, so the
// park doors of fixy include it with no header of the heap.
// src/foundation/alloc/Remote.cpp holds the body of the flush.

#include <foundation/Platform.h>
#include <foundation/core/AllocTag.h>

namespace foundation::alloc {

class OutboxFlushed;

namespace detail {

// The body of the flush (src/foundation/alloc/Remote.cpp).  Each door that
// reaches it holds the allocation capability at its own call site.
[[nodiscard]] OutboxFlushed flush_calling_outbox_() noexcept;

}  // namespace detail

// The proof that the outbox of the calling thread held no open envelope at
// the end of a flush (the proof).
class [[nodiscard]] OutboxFlushed final {
public:
    OutboxFlushed(OutboxFlushed const&) = delete("a proof of a flush holds for the call that made it only");
    OutboxFlushed& operator=(OutboxFlushed const&) = delete("a proof of a flush holds for the call that made it only");
    // A user-provided destructor and constructor, so the proof is neither
    // trivially copyable nor an implicit-lifetime type, and no bit_cast or
    // start_lifetime_as builds it with no flush.
    constexpr ~OutboxFlushed() {}

private:
    friend OutboxFlushed detail::flush_calling_outbox_() noexcept;
    constexpr OutboxFlushed() noexcept {}
};

// Posts each open envelope of the outbox of the heap of the calling thread to
// its owner (the open envelopes), with the allocation capability (the
// capability).  The door is inline and reads nothing of the tag, so no caller
// takes the address of the tag, as for claim_thread_heap of
// foundation/alloc/HeapState.h.  Complexity: O(1) with no open envelope, else
// one exchange for each open envelope and O(64) slot reads.  The first flush after
// a flip of the purge epoch adds one slice of a page step (the cost).
[[nodiscard, gnu::always_inline]] inline OutboxFlushed
flush_thread_outbox(::foundation::core::Alloc const& capability) noexcept {
    static_cast<void>(capability);
    return detail::flush_calling_outbox_();
}

}  // namespace foundation::alloc
