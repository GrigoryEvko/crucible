// Negative compile test.  This file must fail to compile.
//
// The body of with_session stores no borrow outside its call (SessionBody of
// fixy/session/Handle.h).  This body puts a View of its own array into a View
// of the caller that it captures by reference, and the caller would then read
// an ended array.
//
// Expected diagnostic: use of the deleted overload of with_session, at the
// call.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_with_session_body_stores_a_view_in_a_capture_types {
namespace s = ::fixy::session;
struct Count {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int count = 0;
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_with_session_body_stores_a_view_in_a_capture_types

int main() {
    using namespace neg_sess_with_session_body_stores_a_view_in_a_capture_types;
    const auto ctx = ::foundation::effects::testing::foreground();
    ::fixy::View<int const> outer{};
    static_cast<void>(s::with_session<Proto>(ctx, Count{}, [&outer](auto head) noexcept {
        ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
        ::fixy::View<int const>& second = outer;
        second = local.view();
        return std::move(head).send(1, [](Count&, int&) noexcept { return true; });
    }));
    return static_cast<int>(outer.size());
}
