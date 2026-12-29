// Negative compile test.  This file must fail to compile.
//
// The write of a send is an object of a class with no name, and the class has two calls.
// The first one is const, and the step runs the second one.  That call can store a View of
// its own local in the write, and the next try reads it.  Such a class is no lambda, so the
// send reads both calls and refuses the write at its store twin (is_lambda_class_ of
// foundation/core/TypeWalk.h).
//
// Expected diagnostic: the deleted send, with the reason of a body that stores a borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <utility>

namespace neg_sess_send_write_of_a_class_with_no_name_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int count = 0;
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_send_write_of_a_class_with_no_name_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_send_write_of_a_class_with_no_name_types;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    struct {
        ::fixy::View<int const> kept{};
        bool operator()(Wire& wire, int& value) const noexcept { return wire.count == value; }
        bool operator()(Wire& wire, int& value) noexcept {
            kept = ::fixy::View<int const>{};
            wire.count = value;
            return true;
        }
    } write{};
    auto at_end = std::move(head).send(1, write);
    static_cast<void>(std::move(at_end).close());
    return 0;
}
