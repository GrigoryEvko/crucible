// Tests of foundation/core/WorkChain.h and foundation/core/TurnLines.h on one thread.
//
// A chain gives back the index and the object that it holds, for each length.  The lines of
// a dialog give each kind of item of ring_items.h from the poll place and from each look
// place, in the turn of its message and in no other turn, over some rounds of the turn.

#include <foundation/core/TurnLines.h>
#include <foundation/core/WorkChain.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "ring_items.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace core = ::foundation::core;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

void test_a_chain_holds_each_value() {
    std::uint64_t const object = 5;
    for (std::uint64_t steps = 0; steps < 70; steps += 23) {
        core::WorkChain chain = core::WorkChain::after(~steps);
        chain.wait(core::WorkSteps{steps});
        for (core::Index<8> const at : ::fixy::IndexRange<8>{})
            CRUCIBLE_TEST_ASSERT(kTest, chain.hold(at) == at);
        CRUCIBLE_TEST_ASSERT(kTest, chain.with_held(object, [&object](std::uint64_t const& held) noexcept {
            return __builtin_addressof(held) == __builtin_addressof(object) && held == 5;
        }));
    }
    CRUCIBLE_TEST_ASSERT(kTest, core::WorkChain{}.hold(core::Index<8>::mask(6)).raw() == 6);
}

// The item of the turn stands in each place, and no place gives it in another turn.
template <class Kind, class Lines>
void test_each_place(Lines const& lines, core::TurnCount turn, std::uint64_t number) {
    using Item = typename Kind::Item;
    auto const expected = ::fixy::Option<Item>::some(Kind::make(number));
    core::TurnCount const next = turn.next();
    core::WorkChain chain = core::WorkChain::after(number);
    chain.wait(core::WorkSteps{std::uint64_t{3}});
    CRUCIBLE_TEST_ASSERT(kTest, lines.poll(turn) == expected && lines.poll_after(turn, chain) == expected);
    CRUCIBLE_TEST_ASSERT(kTest, lines.poll(next).is_none() && lines.poll(next.next()).is_none());
    if constexpr (Lines::has_looks) {
        for (core::Index<Lines::look_count> const at : ::fixy::IndexRange<Lines::look_count>{}) {
            lines.ask(turn, at);
            CRUCIBLE_TEST_ASSERT(kTest, lines.look(turn, chain.hold(typename Lines::LookIndex{at})) == expected);
            // The other set of places holds the message before, or none.
            CRUCIBLE_TEST_ASSERT(kTest, lines.look(next, at).is_none());
            CRUCIBLE_TEST_ASSERT(kTest, lines.look(next.next(), at).is_none());
        }
    }
}

template <class Kind, core::TurnHalf Half>
void test_the_lines_take_a_kind() {
    core::TurnLines<typename Kind::Item, Half> lines{};
    core::TurnCount turn{};
    for (std::uint64_t number = 0; number < 9; ++number) {
        turn = turn.next();
        CRUCIBLE_TEST_ASSERT(kTest, lines.poll(turn).is_none());
        lines.own_ahead(turn);
        lines.publish(turn, Kind::make(number));
        test_each_place<Kind>(lines, turn, number);
    }
}

}  // namespace

int main() {
    test_a_chain_holds_each_value();
    foundation_test::for_each_ring_item([]<class Kind>() {
        test_the_lines_take_a_kind<Kind, core::TurnHalf::first>();
        test_the_lines_take_a_kind<Kind, core::TurnHalf::second>();
    });
    return 0;
}
