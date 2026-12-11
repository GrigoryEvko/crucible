// The recorder outside a crash-aware endpoint forwards a crash that
// falls between a label and the payload of its branch.  The recorder adds
// no route around the crash transport, which refuses the position.

#include <fixy/session/Recording.h>

#include <cstddef>
#include <utility>

namespace s = fixy::session;

namespace {
struct Alice {};
struct Bob {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
using Proto = s::Select<s::Send<int, s::End>>;
}  // namespace

int main() {
    s::CrashCell<Bob, Alice> peer_cell;
    s::CrashCell<Alice, Bob> own_cell;
    s::SessionEventLog log;
    const ::foundation::effects::detail::ctx_witnesses::BgWitness ctx{::foundation::effects::testing::bg()};
    auto handle = s::mint_recorded_session(
        s::mint_crash_session<Proto, Alice, Bob>(ctx, Wire{}, peer_cell, s::mint_crash_writer(own_cell)),
        s::mint_session_event_writer(::foundation::effects::testing::test().alloc, log), s::RoleTagId{1},
        s::RoleTagId{2});
    auto half_sent =
        std::move(handle).template select<0>([](Wire&, ::fixy::session::LabelWord) noexcept { return true; });
    (void)std::move(half_sent).crash(s::CrashCause::Abort);
    return 0;
}
