#pragma once

// The memory policy of the calling thread as the kernel holds it, for a test of fixy/os/LocalMemoryPolicy.h.  The door of
// fixy/os/NumaPlacement.h reads and sets it.
//
//   has_memory_policy(kind)   true when the kernel gives the thread the policy of the kind.  A refused read is false
//   prefer_first_node()       gives the thread the policy MPOL_PREFERRED for node 0, as a program or numactl does.  Each
//                             host has that node

#include <fixy/Ctx.h>
#include <fixy/os/NumaPlacement.h>
#include <foundation/effects/Effect.h>

namespace crucible::test {

[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_policy_probe() noexcept {
    return ::fixy::BgLoadCtx{::foundation::effects::testing::bg()};
}

[[nodiscard]] inline bool has_memory_policy(::fixy::numa::ThreadPolicyKind kind) noexcept {
    return ::fixy::numa::read_thread_memory_policy(grant_policy_probe())
        .is_ok_and([kind](::fixy::numa::ThreadMemoryPolicy const& found) noexcept { return found.kind == kind; });
}

[[nodiscard]] inline bool prefer_first_node() noexcept {
    return ::fixy::numa::set_thread_memory_policy(
               grant_policy_probe(),
               ::fixy::numa::ThreadMemoryPolicy{.kind = ::fixy::numa::ThreadPolicyKind::preferred,
                                                .nodes = ::fixy::numa_node_set_of(::fixy::NumaNodeId::constant<0>())})
        .is_ok();
}

}  // namespace crucible::test
