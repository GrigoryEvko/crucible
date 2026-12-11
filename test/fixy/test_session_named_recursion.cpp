// Named recursion of the protocol layer (fixy/session/Protocol.h): Rec<Name,
// Body> binds the back node Var<Name>, and a Var reaches its binder across an
// inner binder.  The type checks read well-formedness, the dual, the
// composition and the unfold.

#include <fixy/check/Check.h>
#include <fixy/Ctx.h>
#include <fixy/session/Delegate.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Protocol.h>
#include <fixy/session/Recording.h>
#include <fixy/session/Subtype.h>

#include <type_traits>

namespace test_session_named_recursion_types {

namespace s = ::fixy::session;
namespace tr = ::fixy::session::transition;

// The names of the binders.  Each is a class.
struct Outer {};
struct Inner {};

// Two nested loops: the inner loop goes on with Var<Inner>, or leaves to the
// outer loop with Var<Outer>.
using Two =
    s::Rec<Outer, s::Recv<int, s::Rec<Inner, s::Select<s::Send<int, s::Var<Inner>>, s::Send<bool, s::Var<Outer>>>>>>;
using TwoDual =
    s::Rec<Outer, s::Send<int, s::Rec<Inner, s::Offer<s::Recv<int, s::Var<Inner>>, s::Recv<bool, s::Var<Outer>>>>>>;

// Well-formedness.
static_assert(s::is_well_formed_v<Two>);
static_assert(s::is_well_formed_v<s::Rec<Outer, s::Send<int, s::Continue>>>, "a Continue binds the nearest Rec");
static_assert(s::is_well_formed_v<s::Loop<s::Rec<Inner, s::Send<int, s::Select<s::Var<Inner>, s::Continue>>>>>,
              "a Continue under a Rec binds the Rec, and the Loop above stays a binder");
static_assert(!s::is_well_formed_v<s::Send<int, s::Var<Outer>>>, "a Var with no binder");
static_assert(!s::is_well_formed_v<s::Rec<Inner, s::Send<int, s::Var<Outer>>>>, "a Var with no binder of its name");
static_assert(!s::is_well_formed_v<s::Rec<Outer, s::Var<Outer>>>, "a Var with no step since its binder");
static_assert(!s::is_well_formed_v<s::Rec<Outer, s::Rec<Inner, s::Var<Outer>>>>,
              "an inner binder is no guard of the outer one");
static_assert(s::is_well_formed_v<s::Rec<Outer, s::Send<int, s::Rec<Inner, s::Var<Outer>>>>>,
              "a step above the inner binder guards the outer one");
static_assert(!s::is_well_formed_v<s::Rec<Outer, s::Send<int, s::Rec<Outer, s::Recv<int, s::Var<Outer>>>>>>,
              "a Rec inside a Rec of the same name");
static_assert(!s::is_well_formed_v<s::Rec<Outer, s::End>>, "a loop over a terminal");

// The diagnostics name the node and the rule.
static_assert(tr::first_recursion_fault(^^s::combinators, ^^Two).fault == tr::recursion_fault::none);
static_assert(tr::first_recursion_fault(^^s::combinators, ^^s::Send<int, s::Var<Outer>>).fault
              == tr::recursion_fault::back_has_no_binder);
static_assert(tr::first_recursion_fault(^^s::combinators,
                                        ^^s::Rec<Outer, s::Send<int, s::Rec<Outer, s::Recv<int, s::Var<Outer>>>>>)
                  .fault
              == tr::recursion_fault::binder_name_shadowed);
static_assert(tr::first_recursion_fault(^^s::combinators, ^^s::Rec<Outer, s::Rec<Inner, s::Var<Outer>>>).node_type
              == ^^s::Var<Outer>);

// The dual keeps each name, and the dual of the dual is the protocol.
static_assert(std::is_same_v<s::dual_of_t<Two>, TwoDual>);
static_assert(std::is_same_v<s::dual_of_t<TwoDual>, Two>);
static_assert(s::is_dual_v<Two, TwoDual>);

// The composition replaces the End of the prefix and keeps each binder of
// the suffix with its name.
using Exit = s::Rec<Outer, s::Select<s::Send<int, s::Var<Outer>>, s::End>>;
static_assert(std::is_same_v<s::compose_t<s::Send<bool, s::End>, Exit>, s::Send<bool, Exit>>);
// A suffix with a Var that it does not bind has an open back node.
static_assert(tr::has_open_back(^^s::combinators, ^^s::Send<int, s::Var<Outer>>));
static_assert(!tr::has_open_back(^^s::combinators, ^^Two));
static_assert(tr::has_open_back(^^s::combinators, ^^s::Rec<Inner, s::Send<int, s::Var<Outer>>>),
              "a binder of another name does not bind the Var");

// The unfold of the outer binder replaces each Var<Outer>, also inside the
// inner binder, and keeps each Var<Inner>.
using TwoUnfolded = s::Recv<int, s::Rec<Inner, s::Select<s::Send<int, s::Var<Inner>>, s::Send<bool, Two>>>>;
static_assert(tr::unfold_of(^^s::combinators, ^^Two) == std::meta::dealias(^^TwoUnfolded));
// The unfold of a binder with no name stops at an inner binder, as before.
using Plain = s::Loop<s::Recv<int, s::Loop<s::Send<int, s::Continue>>>>;
static_assert(tr::unfold_of(^^s::combinators, ^^Plain) == ^^s::Recv<int, s::Loop<s::Send<int, s::Continue>>>);

// Alpha-equivalence: two protocols that differ only in the names of their
// binders are one protocol.  The spelling by position, the canonical
// spelling, the dual check, the refinement and the hash of a log read each
// binder by its position.
struct Ping {};
struct Pong {};
using TwoRenamed =
    s::Rec<Ping, s::Recv<int, s::Rec<Pong, s::Select<s::Send<int, s::Var<Pong>>, s::Send<bool, s::Var<Ping>>>>>>;
using TwoRenamedDual =
    s::Rec<Ping, s::Send<int, s::Rec<Pong, s::Offer<s::Recv<int, s::Var<Pong>>, s::Recv<bool, s::Var<Ping>>>>>>;
static_assert(!std::is_same_v<Two, TwoRenamed>);
static_assert(std::is_same_v<s::binders_by_position_t<Two>, s::binders_by_position_t<TwoRenamed>>);
static_assert(
    std::is_same_v<
        s::binders_by_position_t<Two>,
        s::Rec<tr::binder_level<0>,
               s::Recv<int, s::Rec<tr::binder_level<1>, s::Select<s::Send<int, s::Var<tr::binder_level<1>>>,
                                                                  s::Send<bool, s::Var<tr::binder_level<0>>>>>>>>);
static_assert(std::is_same_v<s::canonical_t<Two>, s::canonical_t<TwoRenamed>>);
static_assert(s::is_well_formed_v<s::binders_by_position_t<Two>>, "the spelling by position is well-formed");
// A role written with Ping and Pong faces its peer written with Outer and
// Inner.
static_assert(s::is_dual_v<TwoRenamed, TwoDual> && s::is_dual_v<Two, TwoRenamedDual>);
// Swapping the names of the two binders is another protocol: the Var of the
// inner loop then names the outer one.
using TwoSwapped =
    s::Rec<Inner, s::Recv<int, s::Rec<Outer, s::Select<s::Send<int, s::Var<Inner>>, s::Send<bool, s::Var<Outer>>>>>>;
static_assert(!std::is_same_v<s::binders_by_position_t<Two>, s::binders_by_position_t<TwoSwapped>>);
static_assert(!s::is_dual_v<TwoSwapped, TwoDual>);
// The refinement relates the two spellings both ways.
static_assert(s::is_subtype_sync_v<Two, TwoRenamed> && s::is_subtype_sync_v<TwoRenamed, Two>);
static_assert(!s::is_subtype_sync_v<Two, TwoSwapped>);
// The hash of a protocol in a log does not change with a rename of a binder.
static_assert(s::default_proto_hash<Two> == s::default_proto_hash<TwoRenamed>);
static_assert(s::default_proto_hash<Two> != s::default_proto_hash<TwoSwapped>);

}  // namespace test_session_named_recursion_types

namespace test_session_named_recursion_types {

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The Resource of the run: a count of the received values and a sum of the
// sent ones.  A receive gives the next count.
struct Tally {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int sent = 0;
    int received = 0;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};

inline constexpr auto read_int = [](Tally& tally) noexcept -> ::fixy::Option<int> {
    ++tally.received;
    return ::fixy::some(tally.received);
};
inline constexpr auto write_int = [](Tally& tally, int& value) noexcept {
    tally.sent += value;
    return true;
};
inline constexpr auto write_bool = [](Tally& tally, bool& value) noexcept {
    tally.sent += value ? 100 : 0;
    return true;
};
inline constexpr auto write_label = [](Tally&, s::LabelWord) noexcept { return true; };

// The two nested loops with an exit: the inner loop goes on, goes back to the
// outer loop, or ends.
using TwoWithExit =
    s::Rec<Outer,
           s::Recv<int, s::Rec<Inner, s::Select<s::Send<int, s::Var<Inner>>, s::Send<bool, s::Var<Outer>>, s::End>>>>;
using InnerChoice = s::Select<s::Send<int, s::Var<Inner>>, s::Send<bool, s::Var<Outer>>, s::End>;

// A handle steps the inner loop two times, goes back to the outer loop by its
// name, receives again, and ends.  The type of each handle names the place
// in the protocol: the inner choice after an inner turn, and the receive of
// the outer loop after the Var of the outer loop.
void run_two_nested_loops() {
    auto start = s::mint_session<TwoWithExit>(kTest, Tally{});
    auto [first, at_inner] = std::move(start).recv(read_int);
    static_assert(s::is_select_v<typename decltype(at_inner)::protocol>);
    auto again = std::move(at_inner).template select<0>(write_label).send(10, write_int);
    static_assert(s::is_select_v<typename decltype(again)::protocol>, "Var<Inner> enters the inner loop again");
    auto outer = std::move(again).template select<1>(write_label).send(true, write_bool);
    static_assert(s::is_recv_v<typename decltype(outer)::protocol>,
                  "Var<Outer> leaves the inner loop for the outer one");
    auto [second, at_inner_again] = std::move(outer).recv(read_int);
    Tally const tally = std::move(at_inner_again).template select<2>(write_label).close();
    CRUCIBLE_TEST_ASSERT(kTest, first == 1 && second == 2);
    CRUCIBLE_TEST_ASSERT(kTest, tally.sent == 110 && tally.received == 2);
}

// A handle inside its own loop travels as a DelegatedSession at its closed
// position: each Continue of its loop becomes the loop, so the recipient runs
// it with no loop context and goes on with the loop.
using Turns = s::Loop<s::Send<int, s::Select<s::Continue, s::End>>>;
struct Turn {};
using NamedTurns = s::Rec<Turn, s::Send<int, s::Select<s::Var<Turn>, s::End>>>;

void run_delegation_inside_a_loop() {
    auto start = s::mint_session<Turns>(kTest, Tally{});
    auto chooser = std::move(start).send(1, write_int);
    static_assert(!std::is_void_v<typename decltype(chooser)::loop_ctx>, "the handle stands inside its loop");
    auto carried = s::mint_delegated_session(std::move(chooser));
    static_assert(std::is_same_v<typename decltype(carried)::inner_proto, s::Select<Turns, s::End>>,
                  "the Continue of the loop becomes the loop");
    auto taken = std::move(carried).accept();
    static_assert(std::is_void_v<typename decltype(taken)::loop_ctx>);
    auto again = std::move(taken).template select<0>(write_label).send(2, write_int);
    Tally const tally = std::move(again).template select<1>(write_label).close();
    CRUCIBLE_TEST_ASSERT(kTest, tally.sent == 3);

    auto named = s::mint_session<NamedTurns>(kTest, Tally{});
    auto named_chooser = std::move(named).send(4, write_int);
    auto named_carried = s::mint_delegated_session(std::move(named_chooser));
    static_assert(std::is_same_v<typename decltype(named_carried)::inner_proto, s::Select<NamedTurns, s::End>>,
                  "the Var of the Rec was the Rec already, and the position keeps it");
    auto named_again = std::move(named_carried).accept().template select<0>(write_label).send(5, write_int);
    Tally const named_tally = std::move(named_again).template select<1>(write_label).close();
    CRUCIBLE_TEST_ASSERT(kTest, named_tally.sent == 9);
}

}  // namespace

}  // namespace test_session_named_recursion_types

int main() {
    test_session_named_recursion_types::run_delegation_inside_a_loop();
    ::fixy::session::ensure_recursion_well_formed<test_session_named_recursion_types::Two>();
    test_session_named_recursion_types::run_two_nested_loops();
    ::fixy::check::pass(::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                        "test_session_named_recursion: OK\n");
    return 0;
}
