// Negative compile test.  This file must fail to compile.
//
// The threads of run_beside_each borrow a channel, and the continuation owns the Box of the channel
// and ends it.  A thread can still read the channel then.
//
// Expected diagnostic: the reason of run_beside_each for a channel of another body.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace {

struct WireTag {};

template <class Wire>
void run_all(::fixy::BgLoadCtx const& ctx, Wire& wire, ::fixy::Box<Wire>&& channel) noexcept {
    ::fixy::thread::run_beside_each(
        ctx, ::fixy::thread::ThreadOptions{}, ::fixy::thread::BesideCount<2>::check(2).expect("2 is at most 2"),
        [&wire](::fixy::thread::BesideIndex /*index*/) noexcept { static_cast<void>(wire.capacity()); },
        [owner = std::move(channel)]() mutable noexcept { ::fixy::Box<Wire> const last = std::move(owner); })
        .expect("the thread door starts the threads");
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Wire = cc::channel_t<int, 2, decltype(root)>;
    ::foundation::linear::drop(std::move(root));
    ::fixy::Box<Wire> channel = ::fixy::mint_box<Wire>(eff::testing::test().alloc);
    run_all(ctx, *channel, std::move(channel));
    return 0;
}
