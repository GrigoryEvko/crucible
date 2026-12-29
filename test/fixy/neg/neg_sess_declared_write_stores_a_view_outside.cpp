// Negative compile test.  This file must fail to compile.
//
// The write of a send declares its wait, so the step calls it one time.  It captures a View
// of its caller by reference.  The call can store a View of its own local there, and the
// caller reads it after the step.  The send refuses the write at its store twin
// (StoringWrite of fixy/session/Transport.h).
//
// Expected diagnostic: the deleted send, with the reason of a body that stores a borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <utility>

namespace neg_sess_declared_write_stores_a_view_outside_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int count = 0;
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_declared_write_stores_a_view_outside_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_declared_write_stores_a_view_outside_types;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    ::fixy::View<int const> outer{};
    auto at_end = std::move(head).send(1, [&outer](Wire& wire, int&& value, s::watch::wait_scope&) noexcept {
        outer = ::fixy::View<int const>{};
        wire.count = value;
    });
    static_cast<void>(std::move(at_end).close());
    return outer.size() == 0 ? 0 : 1;
}
