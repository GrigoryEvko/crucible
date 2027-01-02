// The left side sends two messages before it receives, and the two ends
// state a channel that holds one message each way.  The relation admits
// the pair at capacity two, but the mint checks at the capacity that the
// ends state, so it refuses the pair.

#include <fixy/session/AsyncChannel.h>

#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace s = ::fixy::session;
namespace perm = ::foundation::permissions;
namespace eff = ::foundation::effects;

namespace tags {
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
}  // namespace tags

namespace {
using BgCtx = eff::detail::ctx_witnesses::BgWitness;
struct Ping {};
struct Pong {};
struct NarrowEnd {
    static constexpr std::size_t channel_capacity = 1;
    static constexpr std::size_t sure_room = channel_capacity;
};
using EagerLeft = s::Send<Ping, s::Send<Ping, s::Recv<Pong, s::End>>>;
using PatientRight = s::Send<Pong, s::Recv<Ping, s::Recv<Ping, s::End>>>;

struct AnyBody {
    template <typename Head, typename View>
    auto operator()(Head head, View const&, auto const&) noexcept {
        return head;
    }
};
}  // namespace

int main() {
    const BgCtx ctx{eff::testing::bg()};
    auto back = s::mint_forked_async_channel<EagerLeft, PatientRight, tags::Left, tags::Right>(
        ctx, perm::mint_permission_root<tags::Whole>(), NarrowEnd{}, NarrowEnd{}, AnyBody{}, AnyBody{});
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    return 0;
}
