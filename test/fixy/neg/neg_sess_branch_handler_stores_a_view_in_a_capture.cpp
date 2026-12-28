// Negative compile test.  This file must fail to compile.
//
// The handler of a branch stores no borrow outside its call
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h).  This handler puts
// a View of its own array into a View of the caller that it captures by
// reference, and the caller would then read an ended array.
//
// Expected diagnostic: use of the deleted overload of branch, at the call.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_branch_handler_stores_a_view_in_a_capture_types {
namespace s = ::fixy::session;
struct Count {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int count = 0;
};
using Proto = s::Offer<s::End, s::End>;
}  // namespace neg_sess_branch_handler_stores_a_view_in_a_capture_types

int main() {
    using namespace neg_sess_branch_handler_stores_a_view_in_a_capture_types;
    const auto ctx = ::foundation::effects::testing::foreground();
    ::fixy::View<int const> outer{};
    std::move(s::mint_session<Proto>(ctx, Count{}))
        .branch([](Count&) noexcept { return ::fixy::some(s::LabelWord{0}); },
                [&outer](auto next) noexcept {
                    ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
                    ::fixy::View<int const>& second = outer;
                    second = local.view();
                    static_cast<void>(std::move(next).close());
                });
    return static_cast<int>(outer.size());
}
