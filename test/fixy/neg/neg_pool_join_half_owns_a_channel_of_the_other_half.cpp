// Negative compile test.  This file must fail to compile.
//
// The first half of a join on a pool of workers borrows a channel.  The second half owns the Box of
// the channel and ends it.  A thief can run the second half while the first one still reads the
// channel.
//
// Expected diagnostic: the reason of join for a channel of another body.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/WorkerPool.h>
#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace {

struct WireTag {};
using Worker = cc::PoolWorker<2, 0>;

template <class Wire>
void run_both(Worker& worker, Wire& wire, ::fixy::Box<Wire>&& channel) noexcept {
    // The door of a test asks nothing about waits, so the end of the channel gives the reason.
    worker.join_waiting_halves(
        ::fixy::TestRunnerCtx{eff::testing::test()}, "two halves that share a channel",
        [&wire](Worker& /*near*/) noexcept { static_cast<void>(wire.capacity()); },
        [owner = std::move(channel)](Worker& /*far*/) mutable noexcept {
            ::fixy::Box<Wire> const last = std::move(owner);
        });
}

}  // namespace

int main() {
    cc::WorkerPlan<2> const plan = cc::WorkerPlan<2>::flat(cc::WorkerCount{2});
    return cc::run_worker_pool<2>(
               ::fixy::BgLoadCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, plan,
               [](Worker& caller) noexcept {
                   auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
                   using Wire = cc::channel_t<int, 2, decltype(root)>;
                   ::foundation::linear::drop(std::move(root));
                   ::fixy::Box<Wire> channel = ::fixy::mint_box<Wire>(eff::testing::test().alloc);
                   run_both(caller, *channel, std::move(channel));
                   return 0;
               })
        .expect("the pool starts its workers");
}
