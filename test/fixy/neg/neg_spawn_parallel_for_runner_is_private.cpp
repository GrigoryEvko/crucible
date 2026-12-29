// Negative compile test.  This file must fail to compile.
//
// The fan-out of mint_parallel_for starts one thread per shard.  That is
// the work of the mint, so only the mint may reach it: the fan-out is a
// private static member of ParallelForRunner, and the mint is its only
// friend.  A free function in a detail namespace once held it, and any
// translation unit could start threads through it with no context at all.
//
// This caller hands over a background context, a state of a loop and a work
// of each worker, so the only rejection left is the access check.
//
// Expected diagnostic: the fan-out is private within this context.

#include <fixy/concurrent/Spawn.h>
#include <foundation/permissions/Permission.h>

#include "../region_arena.h"

#include <utility>

namespace eff = foundation::effects;

namespace {
struct RegionWhole {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

// The work of each worker, which reads the frame of its worker.
inline constexpr auto kWork = [](auto const& frame) noexcept { static_cast<void>(frame); };

int main() {
    eff::detail::ctx_witnesses::BgWitness ctx{eff::testing::bg()};
    test_owned_region::Arena arena = test_owned_region::region_arena();
    auto whole =
        fixy::split_in<2>(fixy::mint_owned_region<int>(eff::testing::test().alloc, arena, ::fixy::ElementCount{0},
                                                       foundation::permissions::mint_permission_root<RegionWhole>()),
                          [&ctx](auto shards) noexcept {
                              [[maybe_unused]] auto started = fixy::spawn::ParallelForRunner::run_workers_<2, kWork>(
                                  ctx, shards, std::size_t{2}, fixy::thread::ThreadOptions{});
                              return shards;
                          });
    (void)whole;
    return 0;
}
