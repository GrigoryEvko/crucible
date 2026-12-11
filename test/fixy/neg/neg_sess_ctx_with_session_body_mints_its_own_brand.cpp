// Every handle of a context-bound with_session carries the brand of its
// body, and only the door of the mints opens a first handle under a brand.
// This body names its own type through deducing this, and opens a fresh
// session under its own brand, to walk it to End and return it in place of
// the session that it got.  The opener takes a SessionOpenKey, which only the
// door of the mints makes, so the body cannot build the key.  A change that
// opens a branded first handle with no key makes this fixture compile.

#include <fixy/session/Entry.h>
#include <fixy/session/Mint.h>

#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <type_traits>
#include <utility>

namespace own_brand_fixture {
namespace s = ::fixy::session;
struct Channel {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    static constexpr s::Network session_network = s::Network::Local;
    [[no_unique_address]] s::MoveOnlyResource move_only{};
};
using Stream = s::Loop<s::Select<s::Send<int, s::Continue>, s::End>>;
}  // namespace own_brand_fixture

int main() {
    namespace s = ::fixy::session;
    using BgCtx = ::foundation::effects::detail::ctx_witnesses::BgWitness;
    const BgCtx ctx{::foundation::effects::testing::bg()};
    auto back = s::with_session<own_brand_fixture::Stream>(
        ctx, own_brand_fixture::Channel{}, [](this auto const& self, auto head) noexcept {
            std::move(head).detach(s::detach_reason::TestInstrumentation{});
            using Brand = s::detail::brand_ctx_t<std::remove_cvref_t<decltype(self)>>;
            auto forged =
                s::HandleFactory::open_<own_brand_fixture::Stream, own_brand_fixture::Channel,
                                        s::DefaultAbandonmentPolicy, ::foundation::permissions::EmptyPermSet, Brand>(
                    s::SessionOpenKey{}, own_brand_fixture::Channel{},
                    s::HoldSlots<::foundation::permissions::EmptyPermSet>{}, s::MintSite{});
            return std::move(forged).template select<1>(s::no_label);
        });
    (void)back;
    return 0;
}
