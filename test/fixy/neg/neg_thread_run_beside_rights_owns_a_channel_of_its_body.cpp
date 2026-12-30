// Negative compile test.  This file must fail to compile.
//
// The threads of run_beside_rights borrow a channel and end their rights, and the continuation owns
// the Box of the channel and ends it.  A thread can still read the channel then.
//
// Expected diagnostic: the reason of run_beside_rights for a channel of another body.

#include "../thread_right.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace {

struct WireTag {};
struct Gate final {};
using Ticket = ::fixy_test::thread_right::Ticket<Gate>;

template <class Wire>
void run_all(::fixy::BgLoadCtx const& ctx, Wire& wire, ::fixy::Box<Wire>&& channel) noexcept {
    ::fixy::Atomic<std::uint32_t> ended{0};
    ::fixy::FixedList<Ticket, 2> tickets{};
    ::fixy::thread::run_beside_rights(
        ctx, ::fixy::thread::ThreadOptions{}, std::move(tickets),
        [&wire, &ended](::fixy::thread::BesideIndex /*index*/, Ticket ticket, auto const& /*own*/) noexcept {
            static_cast<void>(wire.capacity());
            return std::move(ticket).end_at(ended);
        },
        [owner = std::move(channel)]() mutable noexcept { ::fixy::Box<Wire> const last = std::move(owner); })
        .match([](auto) noexcept {},
               [](auto /*refusal*/) noexcept { ::fixy::fatal("the thread door starts the threads"); });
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
