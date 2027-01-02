#pragma once

// The place of a test thread beside its memory.
//
//   stand_near(run)   holds the calling thread on a CPU whose memory node has
//                     the first page of the run.  False when no CPU of the
//                     thread is near, as on a host that tells no node.
//
// A large block on a far node does not take the next region
// (foundation/RegionMoves.h).  The kernel gives the pages of another node when
// the node of the thread has no free one, as on a host under load.  So a test of
// such a block goes to the block, and does not hope for a near one.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Sched.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <cstdint>
#include <utility>

#include "../door_keys.h"

namespace crucible::test {

// Complexity: some system calls for each CPU of the thread.
[[nodiscard]] inline bool stand_near(::foundation::core::View<std::uint8_t const> run) noexcept {
    namespace sched = ::fixy::sched;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    CRUCIBLE_LET_ELSE(node, ::foundation::os::node_of_first_page(run).ok(), false);
    sched::AffinityMask const own =
        sched::read_affinity(ctx, door_key_v<DoorCall::sched_getaffinity>).expect("a thread reads its own mask");
    for (::fixy::CpuIndex const cpu : own) {
        auto pin = sched::apply_affinity_to_cpu(ctx, door_key_v<DoorCall::sched_getaffinity>,
                                                door_key_v<DoorCall::sched_setaffinity>, cpu)
                       .expect("a thread can run on a CPU of its own mask");
        if (::foundation::os::current_node().ok() == ::fixy::some(node)) {
            std::move(pin).keep();
            return true;
        }
        std::move(pin).restore().expect("the thread gets its own mask back");
    }
    return false;
}

}  // namespace crucible::test
