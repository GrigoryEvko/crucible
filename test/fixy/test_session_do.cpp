// The nested sub-protocol Do<Sub, Next, As<SubRole, CallerRole>...> of
// fixy/session/Do.h: the call inlines Sub with each of its roles renamed, and
// composes Next at each End of Sub.  A run steps a handle through the call.

#include <fixy/check/Check.h>
#include <fixy/Ctx.h>
#include <fixy/session/Do.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Projection.h>

#include <type_traits>

namespace test_session_do_types {

namespace s = ::fixy::session;

// The roles of the sub-protocol, and the roles of the caller.
struct Teller {};
struct Asker {};
struct Server {};
struct Client {};
struct Question {};

// The sub-protocol asks the teller a question, and then the asker picks a
// reply.  Its roles are Teller, the peer of the keyed message, and Asker,
// the note of the choice.
using Ask = s::Send<s::PeerMsg<Teller, Question, int>,
                    s::Select<s::Sender<Asker>, s::Send<int, s::End>, s::Send<bool, s::End>>>;
using After = s::Recv<char, s::End>;

using Called = s::Do<Ask, After, s::As<Teller, Server>, s::As<Asker, Client>>;
static_assert(std::is_same_v<Called, s::Send<s::PeerMsg<Server, Question, int>,
                                             s::Select<s::Sender<Client>, s::Send<int, After>, s::Send<bool, After>>>>);
static_assert(s::is_well_formed_v<Called>);
// The order of the pairs does not matter.
static_assert(std::is_same_v<Called, s::Do<Ask, After, s::As<Asker, Client>, s::As<Teller, Server>>>);

// A sub-protocol with no role takes no pair, and its call is its composition.
using Plain = s::Send<int, s::Recv<bool, s::End>>;
static_assert(std::is_same_v<s::Do<Plain, After>, s::compose_t<Plain, After>>);

// A sub-protocol with a loop of its own keeps the loop, and the caller goes
// on at its exit.
struct Turn {};
using Turns = s::Rec<Turn, s::Select<s::Send<int, s::Var<Turn>>, s::End>>;
static_assert(std::is_same_v<s::Do<Turns, After>, s::Rec<Turn, s::Select<s::Send<int, s::Var<Turn>>, After>>>);

// The caller loops around the call: the End of the sub-protocol becomes the
// Var of the loop of the caller.
struct Serve {};
using ServerLoop = s::Rec<Serve, s::Recv<int, s::Do<Plain, s::Var<Serve>>>>;
static_assert(s::is_well_formed_v<ServerLoop>);

}  // namespace test_session_do_types

namespace test_session_do_types {

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

struct Tally {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int sent = 0;
    int received = 0;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};

inline constexpr auto write_int = [](Tally& tally, int& value) noexcept {
    tally.sent += value;
    return true;
};
inline constexpr auto read_bool = [](Tally& tally) noexcept -> ::fixy::Option<bool> {
    ++tally.received;
    return ::fixy::some(true);
};
inline constexpr auto read_int = [](Tally& tally) noexcept -> ::fixy::Option<int> {
    ++tally.received;
    return ::fixy::some(tally.received);
};

// A handle steps the loop of the caller two times through the call, and the
// type of each handle is the place in the protocol.
void run_call_in_a_loop() {
    using Once = s::Rec<Serve, s::Recv<int, s::Do<Plain, s::Select<s::Var<Serve>, s::End>>>>;
    auto start = s::mint_session<Once>(kTest, Tally{});
    auto [first, sent] = std::move(start).recv(read_int);
    auto [flag, choose] = std::move(std::move(sent).send(first, write_int)).recv(read_bool);
    static_assert(s::is_select_v<typename decltype(choose)::protocol>);
    auto again = std::move(choose).template select<0>([](Tally&, s::LabelWord) noexcept { return true; });
    static_assert(s::is_recv_v<typename decltype(again)::protocol>, "the Var of the caller loops around the call");
    auto [second, sent_again] = std::move(again).recv(read_int);
    auto [flag_again, last] = std::move(std::move(sent_again).send(second, write_int)).recv(read_bool);
    Tally const tally = std::move(last).template select<1>([](Tally&, s::LabelWord) noexcept { return true; }).close();
    CRUCIBLE_TEST_ASSERT(kTest, flag && flag_again);
    CRUCIBLE_TEST_ASSERT(kTest, tally.sent == first + second && tally.received == 4);
}

}  // namespace

}  // namespace test_session_do_types

int main() {
    test_session_do_types::run_call_in_a_loop();
    ::fixy::check::pass(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}, "test_session_do: OK\n");
    return 0;
}
