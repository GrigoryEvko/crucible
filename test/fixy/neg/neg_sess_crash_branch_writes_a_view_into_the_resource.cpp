// Negative compile test.  This file must fail to compile.
//
// The branch of a crash session polls the word of the peer itself, before the
// inner handle takes the word.  It lends a Resource that has a borrow slot to
// the poll as const, as each other step does (LentResource of
// fixy/session/Admission.h).  This poll is generic, and its write of a View of
// its own array into the Resource does not compile.
//
// Expected diagnostic: the assignment of the const View of the Resource, in the
// body of the poll.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/CrashTransport.h>

#include <foundation/effects/Ctx.h>

#include <utility>

// These types have external linkage.  The session folds their stable ids,
// and a stable id refuses a type with internal linkage.
namespace neg_sess_crash_branch_writes_a_view_into_the_resource_types {
namespace s = ::fixy::session;
struct Alice {};
struct Bob {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::View<int const> note{};
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Proto = s::Offer<s::Recv<int, s::End>, s::Recv<s::Crash<Bob>, s::End>>;
}  // namespace neg_sess_crash_branch_writes_a_view_into_the_resource_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_crash_branch_writes_a_view_into_the_resource_types;
    s::CrashCell<Bob, Alice> cell;
    s::CrashCell<Alice, Bob> own;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto handle = s::mint_crash_session<Proto, Alice, Bob>(ctx, Wire{}, cell, s::mint_crash_writer(own));
    std::move(handle).branch(
        [](auto& wire) noexcept -> ::fixy::Option<s::LabelWord> {
            ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
            auto& second = wire;
            second.note = local.view();
            return ::fixy::some(s::LabelWord{0});
        },
        [](auto branch) noexcept { static_cast<void>(std::move(branch).crash(s::CrashCause::Abort)); });
    return 0;
}
