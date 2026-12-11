// On a carrier that leaves its process, branch() of an Offer with no
// Otherwise arm gives a Result, whose error gives the carrier back when the
// peer sends a word that no branch names.  A caller that drops the Result
// drops that refusal and its carrier, so the code does not compile.

#include <fixy/Ctx.h>
#include <fixy/session/Projection.h>
#include <fixy/session/VersionedSession.h>

namespace s = fixy::session;

namespace neg_sess_branch_result_dropped_on_a_wire_types {
struct[[= ::foundation::reflect::stable_number{1}]] Grow {};
struct[[= ::foundation::reflect::stable_number{2}]] Shrink {};
struct Socket {
    static constexpr s::SessionReach session_reach = s::SessionReach::Host;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Reader =
    s::Versioned<s::Versions{.oldest = 1, .current = 1},
                 s::Offer<s::Recv<s::Labelled<Grow, void>, s::End>, s::Recv<s::Labelled<Shrink, void>, s::End>>>;
inline constexpr auto read_word = [](Socket&) noexcept -> ::fixy::Option<s::LabelWord> { return ::fixy::none; };
}  // namespace neg_sess_branch_result_dropped_on_a_wire_types

using namespace neg_sess_branch_result_dropped_on_a_wire_types;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    s::mint_session<Reader>(ctx, Socket{}).branch(read_word, [](auto entered) noexcept {
        static_cast<void>(std::move(entered).close());
    });
    return 0;
}
