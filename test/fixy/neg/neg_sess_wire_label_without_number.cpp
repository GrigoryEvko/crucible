// The carrier reaches another host, and the label of a keyed step of the
// versioned protocol declares no wire number.  The word of such a label
// would be the hash of its name, which a rename moves between two builds,
// so the mint of the session refuses the protocol (rule 2 of the section on
// versions of fixy/session/Fold.h).

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_wire_label_without_number_types {
struct Tick {};
struct Socket {
    static constexpr s::SessionReach session_reach = s::SessionReach::Host;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
}  // namespace neg_sess_wire_label_without_number_types

using namespace neg_sess_wire_label_without_number_types;

using Proto = s::Versioned<s::Versions{.oldest = 1, .current = 1}, s::Send<s::Labelled<Tick, int>, s::End>>;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto handle = s::mint_session<Proto>(ctx, Socket{});
    (void)handle;
    return 0;
}
