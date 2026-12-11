// A crash-aware session relays a token with a write that cannot refuse:
// a declared write, which waits in the scope that the handle opened and
// then takes the token.  The peer can crash between the crash check and
// the write, and the token then goes into a queue that no one reads.  A
// crash-aware send accepts only a trying write, which keeps the token
// with the caller while it cannot write it.

#include <fixy/session/CrashTransport.h>

#include <cstddef>
#include <optional>
#include <utility>

namespace s = fixy::session;
namespace fp = foundation::permissions;

// These types have external linkage.  The session folds their stable
// ids, and a stable id refuses a type with internal linkage.
namespace neg_sess_crash_token_send_without_refusal_types {
struct Alice {};
struct Bob {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
struct Region {
    using permission_row = foundation::effects::Row<>;
};
// The one root site of Region, so the protocol names the brand of its roots.
[[nodiscard]] inline auto mint_region_root() noexcept { return fp::mint_permission_root<Region>(); }
using RegionBrand = foundation::brand::brand_of_t<decltype(mint_region_root())>;
using Token = s::Transferable<int, Region, RegionBrand>;
using Relay = s::Recv<Token, s::Select<s::Send<Token, s::End>>>;
}  // namespace neg_sess_crash_token_send_without_refusal_types

using namespace neg_sess_crash_token_send_without_refusal_types;

int main() {
    s::CrashCell<Bob, Alice> cell;
    s::CrashCell<Alice, Bob> own;
    const ::foundation::effects::detail::ctx_witnesses::BgWitness ctx{::foundation::effects::testing::bg()};
    auto handle =
        s::mint_crash_session<Relay, Alice, Bob, s::ReliableSet<Bob>>(ctx, Wire{}, cell, s::mint_crash_writer(own));
    auto [value, reply] = std::move(handle).recv([](Wire&) noexcept {
        auto [message, rest] = s::mint_permission_hold(mint_region_root()).template pack<Region>(1);
        static_cast<void>(std::move(rest).into_permissions());
        return ::fixy::some(std::move(message));
    });
    auto chosen = std::move(reply).template select<0>([](Wire&, ::fixy::session::LabelWord) noexcept { return true; });
    auto sent = std::move(chosen).send(std::move(value), [](Wire&, Token&&, s::watch::wait_scope&) noexcept {});
    (void)std::move(sent.next).close();
    return 0;
}
