#pragma once

// A counter that says "N items processed" is a lie about publication when the
// bump and the publication of those items' side effects sit in different stages
// of a pipeline: a reader that spins on the counter is then released before the
// side effects it was waiting for are visible.  This cell makes the counter
// writable only from the stage that publishes, so the two cannot drift apart.
//
// WriteAuth names the token of the stage that publishes, and Tag names the
// role of the count.  Each write and the read of the writer take the proof of
// the one writer that WriteAuth makes for the role Tag (the proof of the one
// writer of foundation/SoleWriterProof.h).  Only WriteAuth makes such a proof,
// so code with no token of the stage writes no count.  The comment of WriteAuth
// states how one thread at a time holds the token, and how each handoff of it
// is an acquire and release pair.  So the writer reads its own count with no
// order and stores the sum with a release store, with no locked instruction.

#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/TypeParts.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::handle {

// Declare a fresh Tag per pipeline.  Two pipelines that reuse one Tag share a
// cell type even when their WriteAuth differs.
//
// The count is private, each door reads or writes it atomically, and each
// write takes the proof of the one writer, so two threads can use one cell at
// the same time, and the class states synchronized{} (foundation/Transfer.h).
// No door keeps a borrow that a caller gives it, so the cell states
// synchronized_by_proof{} too (foundation/core/TypeParts.h), and a body that
// captures the cell by reference passes the store check.
template <typename Tag, typename WriteAuth>
class[[= ::foundation::transfer::synchronized{}]][[= ::foundation::core::synchronized_by_proof{}]] PublishCommitCell {
public:
    using tag_type = Tag;
    using write_auth_type = WriteAuth;
    // The proof of the one writer of the count, which only WriteAuth makes.
    using writer_proof_type = ::foundation::SoleWriterProof<WriteAuth, Tag>;
    // The sure room of the count in a proof of a wait (foundation/alloc/PlaceFacts.h).  A place is a
    // value that the count did not reach.  A bump waits for no reader, and the count keeps each bump
    // before it, so it is full only after 2^64 - 1 items.
    static constexpr std::size_t sure_room = ~std::size_t{0};

private:
    // The cell of an owner of the Atomic family (foundation/core/Atomic.h), so
    // a model check of the family reaches the count.
    alignas(64)::foundation::core::Atomic<uint64_t, writer_proof_type> value_{uint64_t{0}};

public:
    // Adds delta and gives the count before the add.  The release store pairs
    // with load_acquire below, so a reader that sees the sum sees each write
    // of the writer before the bump.  The count wraps past 2^64 - 1, which a
    // count of items does not reach.
    uint64_t bump_by(writer_proof_type const& proof, uint64_t delta) noexcept {
        uint64_t const before = value_.load_owned(proof);
        value_.store_release(proof, before + delta);
        return before;
    }

    uint64_t bump(writer_proof_type const& proof) noexcept { return bump_by(proof, 1); }

    // The read of the one writer of its own count: the holder of the proof
    // stored each value of the cell, so the read needs no order.  A reader on
    // another thread reads the count with load_acquire.
    [[nodiscard]] uint64_t peek_relaxed(writer_proof_type const& proof) const noexcept {
        return value_.load_owned(proof);
    }

    constexpr PublishCommitCell() noexcept = default;

    PublishCommitCell(const PublishCommitCell&) = delete("PublishCommitCell owns the channel identity; not copyable");
    PublishCommitCell&
    operator=(const PublishCommitCell&) = delete("PublishCommitCell owns the channel identity; not copyable");
    PublishCommitCell(PublishCommitCell&&) = delete("interior atomic crosses thread boundary; cannot move");
    PublishCommitCell& operator=(PublishCommitCell&&) = delete("interior atomic crosses thread boundary; cannot move");

    // Every write the publishing stage made before its bump is visible to a
    // reader that observes the bumped value through this load.  It and the
    // read of the writer, peek_relaxed, are the only reads: a read that takes
    // its order as an argument would admit a release order, which no load
    // can have.
    //
    // No read here is gnu::pure.  The publishing stage changes the value
    // between two reads, and a pure read lets the compiler fold the reads of
    // a wait loop into one.
    [[nodiscard]] uint64_t load_acquire() const noexcept { return value_.load_acquire(); }
};

}  // namespace fixy::handle
