// Negative compile test.  This file must fail to compile.
//
// The handler of a branch holds the handle of its branch, and the close gives
// the Resource back.  A handle shows a Resource that has a borrow slot as const
// (ShownResource of fixy/session/Admission.h).  This handler takes it for
// writing, to put a View of its own array into it, so the reference does not
// bind.
//
// Expected diagnostic: a reference to a Resource that is not const, bound to
// the const Resource, in the handler.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_branch_handler_writes_a_view_into_the_resource_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::View<int const> note{};
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Proto = s::Offer<s::End, s::End>;
}  // namespace neg_sess_branch_handler_writes_a_view_into_the_resource_types

int main() {
    using namespace neg_sess_branch_handler_writes_a_view_into_the_resource_types;
    const auto ctx = ::foundation::effects::testing::foreground();
    Wire const back = std::move(s::mint_session<Proto>(ctx, Wire{}))
                          .branch([](Wire const&) noexcept { return ::fixy::some(s::LabelWord{0}); },
                                  [](auto next) noexcept {
                                      ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
                                      Wire& second = next.resource();
                                      second.note = local.view();
                                      return std::move(next).close();
                                  });
    return static_cast<int>(back.note.size());
}
