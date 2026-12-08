// Negative-compile test.  This file must fail to compile.
//
// The left side sends a computation that needs IO, and the right side
// receives it.  The background context holds Bg and Alloc, and no IO.
// One context runs the two sides of the channel, so it must hold each
// effect that a payload of either side carries, and
// mint_forked_async_channel refuses the call.  The two ends state one
// capacity, each side refines the dual of the other, and the bodies are
// correct.
//
// Expected diagnostic: CtxAdmitsChannelRow is not satisfied.

#include <fixy/session/AsyncChannel.h>

#include <foundation/effects/Computation.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <optional>
#include <type_traits>
#include <utility>

namespace async_row_fixture {
namespace s = ::fixy::session;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

struct Left;
struct Right;
struct Whole {
    using permission_row = eff::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Left {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};

struct RingEnd {
    static constexpr std::size_t channel_capacity = 1;
};
using IoWork = eff::Computation<eff::Row<eff::Effect::IO>, int>;
using LeftProto = s::Send<IoWork, s::End>;
using RightProto = s::Recv<IoWork, s::End>;
using BgCtx = eff::detail::ctx_witnesses::BgWitness;
}  // namespace async_row_fixture

int main() {
    using namespace async_row_fixture;
    const BgCtx ctx{eff::testing::bg()};
    auto back = s::mint_forked_async_channel<LeftProto, RightProto, Left, Right>(
        ctx, perm::mint_permission_root<Whole>(), RingEnd{}, RingEnd{},
        [](auto head, auto const& /*left_view*/, BgCtx const&) noexcept {
            return std::move(head).send(IoWork{7}, [](RingEnd&, IoWork&) noexcept { return true; });
        },
        [](auto head, auto const& /*right_view*/, BgCtx const&) noexcept {
            auto [work, at_end] = std::move(head).recv([](RingEnd&) noexcept { return ::fixy::some(IoWork{7}); });
            (void)work;
            return std::move(at_end);
        });
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    return 0;
}
