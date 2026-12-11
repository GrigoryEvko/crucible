// A crash-aware endpoint sends a label whose branch opens with the
// payload of that label, and crashes before the payload.  The label and
// the payload are one message, so the peer would take the label and wait
// in a branch that has no crash branch.  crash() refuses the position.

#include <fixy/session/CrashTransport.h>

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
    const ::foundation::effects::detail::ctx_witnesses::BgWitness ctx{::foundation::effects::testing::bg()};
    auto handle = s::mint_crash_session<Proto, Alice, Bob>(ctx, Wire{}, peer_cell, s::mint_crash_writer(own_cell));
    auto half_sent =
        std::move(handle).template select<0>([](Wire&, ::fixy::session::LabelWord) noexcept { return true; });
    (void)std::move(half_sent).crash(s::CrashCause::Abort);
    return 0;
}
