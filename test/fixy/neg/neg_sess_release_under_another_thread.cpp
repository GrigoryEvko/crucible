// Negative compile test.  This file must fail to compile.
//
// A bind gives the pinned handle the brand of the thread of its context, and
// the release of the handle takes only a context of that brand.  So a
// handle of one thread and a context of another thread meet in no door.
//
// Violation: the fixture binds a handle under a context of the brand Here,
// and releases it under a context of the brand Elsewhere.
//
// Expected diagnostic: the release finds no context of the thread of the
// handle.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_release_under_another_thread_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int last_sent = 0;
};
using Proto = s::Loop<s::Send<int, s::Continue>>;
struct Here final {};
struct Elsewhere final {};
}  // namespace neg_sess_release_under_another_thread_types

int main() {
    namespace s = ::fixy::session;
    namespace eff = ::foundation::effects;
    using namespace neg_sess_release_under_another_thread_types;
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    auto const here = eff::testing::on_thread<Here>(bg);
    auto const elsewhere = eff::testing::on_thread<Elsewhere>(bg);
    auto bound = s::HandleFactory::bind(here, s::mint_session<Proto>(here, Wire{}));
    auto tracked = s::HandleFactory::release(elsewhere, std::move(bound));
    std::move(tracked).detach(s::detach_reason::TestInstrumentation{});
    return 0;
}
