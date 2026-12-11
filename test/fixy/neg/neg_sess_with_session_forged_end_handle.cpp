// The callback entry point takes back only an End handle of its own
// session.  This body drops the handle it was given, mints a new session
// over a new resource, walks that one to End and returns it.  The new
// handle has no brand, so the body gate refuses it, and the handle the
// body was given cannot be replaced.

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <utility>

namespace {
namespace s = ::fixy::session;
struct Ping {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
using Proto = s::Send<Ping, s::End>;
}  // namespace

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto back = s::with_session<Proto>(ctx, Wire{}, [&ctx](auto head) noexcept {
        std::move(head).detach(s::detach_reason::TestInstrumentation{});
        auto other = s::mint_session<Proto>(ctx, Wire{});
        return std::move(other).send(Ping{}, [](Wire&, Ping&) noexcept { return true; });
    });
    (void)back;
    return 0;
}
