// Three misuses of a DelegatedSession abort with a named diagnostic.
//
//   1. An accept on a DelegatedSession that a move emptied.  A second
//      accept would build a second handle over a Resource that moved.
//   2. A delegation of a handle that a move consumed.  The payload would
//      claim the Resource and the slots that the moved handle holds.  The
//      report names the site of the mint of the handle.
//   3. An assignment over a DelegatedSession that holds a live endpoint.
//      The assignment drops that endpoint, and its policy acts.
//
// Each attack runs in a child process through expect_dies of the Check
// family.  The test passes only when the child ends by SIGABRT and its
// standard error names the rule.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/session/Delegate.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Mint.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>

#include <utility>

namespace {

namespace s = ::fixy::session;

struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int sent = 0;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Inner = s::Send<int, s::End>;

void accept_after_a_move() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto parcel = s::mint_delegated_session(s::mint_session<Inner>(ctx, Wire{}));
    auto kept = std::move(parcel);
    auto second = std::move(parcel).accept();
    (void)kept;
    (void)second;
}

void delegate_a_consumed_handle() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto handle = s::mint_session<Inner>(ctx, Wire{});
    auto kept = std::move(handle);
    auto parcel = s::mint_delegated_session(std::move(handle));
    (void)kept;
    (void)parcel;
}

void assign_over_a_live_endpoint() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto target = s::mint_delegated_session(s::mint_session<Inner>(ctx, Wire{}));
    auto source = s::mint_delegated_session(s::mint_session<Inner>(ctx, Wire{}));
    target = std::move(source);
    (void)target;
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::check::expect_dies(test, accept_after_a_move, ::fixy::TextView{"accept of an empty delegation"});
    ::fixy::check::expect_dies(test, delegate_a_consumed_handle, ::fixy::TextView{"use of a consumed handle"});
    // The report names the site of the mint of the consumed handle.
    ::fixy::check::expect_dies(test, delegate_a_consumed_handle,
                               ::fixy::TextView{"test_session_delegation_aborts.cpp"});
    ::fixy::check::expect_dies(test, assign_over_a_live_endpoint,
                               ::fixy::TextView{"abandonment of a handle that owes its protocol"});
    ::fixy::check::pass(test, "test_session_delegation_aborts: accept after a move, consumed handle and assignment "
                              "over a live endpoint refused\n");
    return 0;
}
