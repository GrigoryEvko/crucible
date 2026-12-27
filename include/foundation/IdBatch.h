#pragma once

// Ids in batches for each thread slot: a domain of ids of the process whose
// shared counter a thread writes one time for each kIdBatchIds ids, as
// get_next_ino of Linux takes the inode numbers of each CPU in batches.
//
//   IdDomain domain{first}   a domain of ids from first on, constinit
//   domain.take()            the next id of the range of the calling thread
//
// Ranges
//   Each thread slot holds a range of ids of the domain, a pair of the next id
//   and the end, in a cell of its block (StaticSlotCell of
//   foundation/SlotCell.h).  A take gives the next id of the range of the
//   calling thread.  When the range is empty, one fetch_add of kIdBatchIds on
//   the counter of the domain gives the slot a new range.  The ranges of two
//   slots never meet, so each id of the domain is unique in the process.  A
//   take writes only the cell of the calling thread, which no other thread
//   writes, so it is a load, a compare and a store.
//
// Identities
//   The run-time ids of the process are such a domain too, but the range of a
//   thread is in a cell of its thread storage (identity_range), and a take claims
//   no slot.  The claim of a slot registers a hook of the end of the thread.  The
//   C library takes a block of malloc for it and the lock of the loader, and it
//   ends the process when it has no memory.  Each reservation of address space
//   takes an identity, also under that lock and with no memory left, so the take
//   must not claim.  A thread loses the rest of its range at its end, at most
//   kIdBatchIds - 1 ids, and the counter has room for 2^54 ranges.
//
// Order
//   The ids of one thread grow.  The ids of two threads do not keep the order
//   of their takes: a thread can take an id below an id that another thread
//   took before.  So a domain fits an id that a reader compares only for
//   equality, such as an Identity of foundation/core/Identity.h or the epoch
//   of an FP scope.
//
// Waste
//   A slot keeps the rest of its range when its thread ends, and the next
//   owner of the slot takes from it.  So at most kIdBatchIds - 1 ids of each
//   slot (kMaxThreadSlots) are never taken.  The counter is 64 bits wide: at
//   one batch in each nanosecond, it gets to 2^64 after more than half a
//   million years, so no domain wraps.
//
// Fork
//   A child after a fork keeps the range of the slot of the thread that called
//   fork, and the parent goes on with the same range.  The ids of the two
//   processes can then be equal, and each one stays unique in its own process.

#include <foundation/Platform.h>
#include <foundation/SlotCell.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>

#include <cstdint>

namespace foundation {

// The ids of one batch: the ids that one fetch_add of a domain gives a slot.
inline constexpr std::uint64_t kIdBatchIds = 1024;

// The range of ids of one domain that one thread slot or one thread holds: the
// next id, and the end past its last id.  A new cell holds the empty range, so
// the first take fills it.
struct IdRange {
    std::uint64_t next{};
    std::uint64_t end{};
};

namespace detail {

// The shared counter of a domain, which gives the ranges.  Many threads take from it at the same time
// (synchronized): each take writes only the range of its caller, and the counter is atomic.
class[[= ::foundation::transfer::synchronized{}]] IdCounter {
public:
    constexpr explicit IdCounter(std::uint64_t first) noexcept : next_range_{first} {}
    IdCounter(IdCounter const&) = delete("a domain is one counter of the process, and a copy would give its ids again");
    IdCounter& operator=(IdCounter const&) = delete("a domain is one counter of the process for its life");
    ~IdCounter() = default;

    // The next id of range.  Only the calling thread uses the range, and it holds ids of this counter alone.
    [[nodiscard, gnu::always_inline]] inline std::uint64_t take_from(IdRange& range) const noexcept {
        if (range.next == range.end) [[unlikely]] {
            refill_(range);
        }
        return range.next++;
    }

private:
    // Gives the range of the calling thread the next batch of the counter.
    [[gnu::cold, gnu::noinline]] void refill_(IdRange& range) const noexcept {
        std::uint64_t const first = next_range_.fetch_add_acq_rel(kIdBatchIds);
        range.next = first;
        range.end = first + kIdBatchIds;
    }

    // The first id of the next batch.  Each take of a domain reads the offset beside its counter, and each
    // refill writes the counter.  So the counter has a cache line of its own.
    alignas(64) mutable core::Atomic<std::uint64_t> next_range_;
};

}  // namespace detail

// The ids of one domain of the process (the ranges).  An object is constinit
// and of static storage, and many threads take from it at the same time
// (synchronized): each take writes only the range of its own thread, and the
// counter is atomic.
//
// An id of a domain is an identity only.  The batch of each slot makes the
// value of an id depend on the thread schedule (the order).  So no id reaches
// a content hash, a persisted record or the order of an output, and a reader
// compares two ids only for equality.  The callers keep to that: an Identity,
// the id of a sole writer and the identity of a slot map keep the word
// private and compare it with ==, and the epoch of an FP scope and a pin event
// meet only a test of equality with the value of the calling thread.
//
// A take inlines into its caller, with three cold calls: the claim of the
// cell, the claim of the slot and the refill of the range.  A value that the
// caller holds live across the take must then live across a call, so the
// compiler keeps it on the stack.  So a caller takes its id before it holds a
// value live.  An FP scope that reads the register and the epoch of before
// ahead of its take spills both values, and the spill adds 3.5 ns to a scope
// of 18 ns on one thread.  So FpScope of foundation/os/FpControl.h takes its
// epoch first, and it keeps the two values in registers.
class[[= ::foundation::transfer::synchronized{}]] IdDomain {
public:
    // A domain whose ids start at first.  It takes no cell until its first
    // take.
    constexpr explicit IdDomain(std::uint64_t first) noexcept : counter_{first} {}
    IdDomain(IdDomain const&) = delete("a domain is one counter of the process, and a copy would give its ids again");
    IdDomain& operator=(IdDomain const&) = delete("a domain is one counter of the process for its life");
    ~IdDomain() = default;

    // The next id of the range of the calling thread.  The first take of a
    // thread claims its slot.  Complexity: one load of the offset of the cell,
    // one load of the thread storage, one load and one store of the range, and
    // one fetch_add for each kIdBatchIds takes of the slot.
    [[nodiscard, gnu::always_inline]] inline std::uint64_t take() const noexcept {
        return counter_.take_from(ranges_.own());
    }

private:
    detail::IdCounter counter_;
    // The range of each slot.
    StaticSlotCell<IdRange> ranges_{};
};

namespace detail {

// The run-time ids of the process: mint_identity and mint_sole_writer of
// foundation/core/Atomic.h take from this counter through take_identity_word.
// It is one object for the process (CRUCIBLE_PROCESS_WIDE), also when two shared
// libraries include this header.
CRUCIBLE_PROCESS_WIDE inline constinit IdCounter const identity_ids{core::detail::first_identity_word};

// The range of the calling thread in identity_ids (the identities).
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local IdRange identity_range{};

}  // namespace detail

}  // namespace foundation
