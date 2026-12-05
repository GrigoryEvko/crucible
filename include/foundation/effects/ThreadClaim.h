#pragma once

// The claim of one thread on one object, with no brand and no registry.
//
// ThreadClaimCell holds the thread that holds the cell, or no thread.  A
// thread takes a free cell, and only the holder gives it up.  No step ends the
// process: a step that the caller cannot take gives false, and it changes
// nothing.  So a door whose caller comes from outside the program, such as a
// C entry of a foreign runtime, gives its refusal on false.  The cell is
// trivially destructible and constinit, so it suits an object in static
// storage that outlives the state that it guards, such as a slot of a table of
// handles.  ProducerClaim of foundation/effects/Ctx.h is the claim of a state
// with a brand, and it keeps the rule that one thread holds each live claim of
// a brand.  This cell keeps no such rule.
//
// The identity
//   The cell is the claim cell of the Atomic family (the claim of a thread of
//   foundation/core/Atomic.h), which reads the identity of the calling thread
//   itself, so no identity leaves the cell and no door takes one.  A thread
//   that ends while it holds the cell leaves it held.  A new thread can get
//   the identity of the ended thread, and it then holds the cell.  So the
//   holder gives the cell up before it ends.
//
// The orders
//   try_claim takes a free cell with a swap of acquire order, and release
//   frees it with a release store.  So each write of the last holder happens
//   before each access of the next holder.  is_held_by_caller compares the
//   holder with the calling thread with relaxed order: only the calling
//   thread stores its own identity, so the compare reads its own last store.

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>

// The cell owns no key of a context, so it stands outside the namespace host,
// whose classes own the keys.
namespace foundation::effects {

class ThreadClaimCell {
public:
    constexpr ThreadClaimCell() noexcept = default;
    ThreadClaimCell(const ThreadClaimCell&) = delete("a claim cell names one holder of one object");
    ThreadClaimCell& operator=(const ThreadClaimCell&) = delete("a claim cell names one holder of one object");
    ThreadClaimCell(ThreadClaimCell&&) = delete("a claim cell names one holder of one object");
    ThreadClaimCell& operator=(ThreadClaimCell&&) = delete("a claim cell names one holder of one object");
    ~ThreadClaimCell() = default;

    // True when the calling thread holds the cell.  A load and a comparison.
    [[nodiscard]] CRUCIBLE_INLINE bool is_held_by_caller() const noexcept { return holder_.is_held_by_caller(); }

    // Takes a free cell for the calling thread.  True when the calling thread
    // holds the cell after the call, also when it held the cell before.  False
    // when another thread holds the cell, and the cell does not change then.
    [[nodiscard]] bool try_claim() noexcept {
        if (holder_.is_held_by_caller()) return true;
        return holder_.try_claim_by_caller();
    }

    // Gives the cell up.  True when the calling thread held the cell, and
    // false with no change when it did not.
    [[nodiscard]] bool release() noexcept {
        if (!is_held_by_caller()) return false;
        holder_.release_by_caller();
        return true;
    }

private:
    // The thread that holds the cell, or no thread.
    ::foundation::core::Atomic<::foundation::core::ThreadIdentity, ::foundation::core::ThreadClaim> holder_{};
};

}  // namespace foundation::effects
