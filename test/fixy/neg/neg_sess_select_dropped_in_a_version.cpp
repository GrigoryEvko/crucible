// Version 1 of the protocol has no Pause, so its choice has two branches, and
// a select of the third branch on the handle of version 1 has no branch to
// pick.  The select refuses the index with one reason.

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Projection.h>

#include <utility>

namespace s = fixy::session;

namespace neg_sess_select_dropped_in_a_version_types {
struct[[= ::foundation::reflect::stable_number{7}]] Grow {};
struct[[= ::foundation::reflect::stable_number{9}]] Shrink {};
struct[[= ::foundation::reflect::stable_number{11}]][[= s::label_since{2}]] Pause {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
}  // namespace neg_sess_select_dropped_in_a_version_types

using namespace neg_sess_select_dropped_in_a_version_types;

using Proto =
    s::Versioned<s::Versions{.oldest = 1, .current = 2},
                 s::Select<s::Send<s::Labelled<Grow, void>, s::End>, s::Send<s::Labelled<Shrink, void>, s::End>,
                           s::Send<s::Labelled<Pause, void>, s::End>>>;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto handle = s::mint_session<s::at_version_t<Proto, 1>>(ctx, Wire{});
    std::move(handle).template select<2>([](Wire&, s::LabelWord) noexcept { return true; });
    return 0;
}
