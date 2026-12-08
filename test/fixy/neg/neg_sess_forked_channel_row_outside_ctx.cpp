// Negative compile test.  This file must fail to compile.
//
// The protocol sends a computation that needs IO.  The background
// context holds Bg and Alloc, and no IO.  One context runs the two sides
// of a forked channel, so it must hold each effect that a payload of
// either side carries, and mint_forked_channel refuses the call.  The
// bodies are correct: with a context that holds IO, the file compiles.
//
// Expected diagnostic: CtxAdmitsChannelRow is not satisfied.

#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>

#include <foundation/effects/Computation.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <optional>
#include <type_traits>
#include <utility>

namespace forked_row_fixture {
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

struct Wire {};
using IoWork = eff::Computation<eff::Row<eff::Effect::IO>, int>;
using Proto = s::Send<IoWork, s::End>;
using BgCtx = eff::detail::ctx_witnesses::BgWitness;
}  // namespace forked_row_fixture

int main() {
    using namespace forked_row_fixture;
    const BgCtx ctx{eff::testing::bg()};
    auto back = s::mint_forked_channel<Proto, Left, Right>(
        ctx, perm::mint_permission_root<Whole>(), Wire{}, Wire{},
        [](auto head, auto const& /*left_view*/, BgCtx const&) noexcept {
            return std::move(head).send(IoWork{7}, [](Wire&, IoWork&) noexcept { return true; });
        },
        [](auto head, auto const& /*right_view*/, BgCtx const&) noexcept {
            auto [work, at_end] = std::move(head).recv([](Wire&) noexcept { return ::fixy::some(IoWork{7}); });
            (void)work;
            return std::move(at_end);
        });
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    return 0;
}
