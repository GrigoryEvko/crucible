#pragma once

// The scratch memory of the packing of a memory plan and of the proof of its
// lives.
//
// The bodies stand in src/PlanLoad.cpp, beside the proof.  The packing is in
// src/BackgroundThreadMemoryPlan.cpp.

#include <fixy/Core.h>
#include <fixy/EpochArena.h>
#include <foundation/Brand.h>

namespace crucible {

// The owner of the epoch arena of the packing of a memory plan.  The background
// thread holds one for its publish epoch, and each test or bench that
// computes a memory plan holds its own.  Two objects of the class share the
// brand of the arena, which no type tells apart.
class PlanScratch {
public:
    struct[[= ::foundation::brand::arena_member_brand{}]] Arena final {
        // The bytes of one plan epoch: each spend of the packing of a plan of a
        // region of the record path, at its largest.  The body sums these
        // spends, so it stands beside the tree that they hold.  Only the
        // constructor of PlanScratch, in the same file, reads it.
        [[nodiscard]] static consteval ::fixy::ByteCount epoch_budget() noexcept;
    };
    using Epoch = ::foundation::alloc::Epoch<::fixy::EpochOf<Arena>>;

    // The scratch of the budget of the tag, with first_step bytes committed
    // (mint_epoch_arena of foundation/alloc/EpochArena.h).
    explicit PlanScratch(::fixy::ArenaBlockSize first_step) noexcept;

    ::fixy::EpochArena<Arena> arena;
};

}  // namespace crucible
