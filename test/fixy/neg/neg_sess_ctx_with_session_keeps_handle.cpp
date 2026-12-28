// The context-bound with_session lends the Resource for the body only.
// This body moves its handle into a field of an object with static
// storage, so the handle would outlive the call, and it returns nothing.
// With no End handle to close, the body gate refuses the call.  The static
// stands in a PROBE region, so the kind loan-key-static of the rule
// process-wide-state gives it no error.

#include <fixy/session/Entry.h>
#include <fixy/session/Mint.h>

#include <foundation/Quarantine.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <type_traits>
#include <utility>

namespace keeps_handle_fixture {
namespace s = ::fixy::session;
struct Channel {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    [[no_unique_address]] s::MoveOnlyResource move_only{};
};
using Stream = s::Loop<s::Select<s::Send<int, s::Continue>, s::End>>;
}  // namespace keeps_handle_fixture

int main() {
    using BgCtx = ::foundation::effects::detail::ctx_witnesses::BgWitness;
    const BgCtx ctx{::foundation::effects::testing::bg()};
    auto back = ::fixy::session::with_session<keeps_handle_fixture::Stream>(
        ctx, keeps_handle_fixture::Channel{}, [](auto head) noexcept {
            struct Holder {
                std::remove_cvref_t<decltype(head)> kept;
            };
            CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[owner-static-rule](loan-key-static, static-linear): the fixture reaches an owner through a static that its rule refuses")
            static Holder holder{std::move(head)};
            CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        });
    (void)back;
    return 0;
}
