// branch_indexed reads the word of a choice as branch does.  A read of the
// word that returns the word itself waits inside its own call, where the
// watch does not see it, so branch_indexed refuses it with the same reason.

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <cstddef>
#include <utility>

namespace s = ::fixy::session;

namespace neg_sess_branch_indexed_read_waits_in_secret_types {
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    std::size_t word = 0;
};
using Choice = s::Offer<s::End, s::End>;
}  // namespace neg_sess_branch_indexed_read_waits_in_secret_types

using namespace neg_sess_branch_indexed_read_waits_in_secret_types;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Choice>(ctx, Wire{});
    std::move(head).branch_indexed([](Wire& wire) noexcept { return wire.word; },
                                   [](auto, auto at_end) noexcept { static_cast<void>(std::move(at_end).close()); });
    return 0;
}
