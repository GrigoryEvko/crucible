// Tests of the atomic bit set of foundation/core/AtomicBitSet.h: each verb on
// one thread, at counts that end inside a word, at a word and past a word, the
// keys of an Id and of an enum, and two races: threads that claim each key of
// a set, and threads that take each key of a full set, so each key goes to one
// thread.

#include <foundation/core/AtomicBitSet.h>

#include <foundation/Platform.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/effects/Effect.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>

#include <cstddef>
#include <cstdint>

namespace {

using ::foundation::core::AtomicBitSet;
using ::foundation::core::Index;
using ::foundation::core::index;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

struct LaneTag final {};
using LaneId = ::foundation::core::Id<LaneTag, std::uint16_t>;

enum class Hand : std::uint8_t {
    left,
    middle,
    right
};

// The count of the keys of a set, through its snapshot.
template <std::size_t N, class Key>
[[nodiscard]] std::size_t count_of(AtomicBitSet<N, Key> const& set) noexcept {
    return set.snapshot().size();
}

// set, reset, take and test at the edges of the words of a set of 130 keys.
void test_one_thread_verbs() {
    AtomicBitSet<130> set{};
    set.set(index<0>());
    set.set(index<63>());
    set.set(index<64>());
    set.set(index<129>());
    CRUCIBLE_TEST_ASSERT(kTest, set.test(index<0>()) && set.test(index<63>()) && set.test(index<64>()));
    CRUCIBLE_TEST_ASSERT(kTest, set.test(index<129>()) && !set.test(index<1>()) && count_of(set) == 4);
    CRUCIBLE_TEST_ASSERT(kTest, set.take(index<63>()) && !set.take(index<63>()) && !set.test(index<63>()));
    set.reset(index<64>());
    set.reset(index<65>());
    CRUCIBLE_TEST_ASSERT(kTest, !set.test(index<64>()) && count_of(set) == 2);
    ::fixy::check::pass(kTest, "  one_thread_verbs: PASSED\n");
}

// take_first_in takes the first held key of a run, in the order of the
// positions, across a word, and gives no value for an empty run.
void test_take_first_in_a_run() {
    AtomicBitSet<130> set{};
    set.set(index<3>());
    set.set(index<70>());
    set.set(index<128>());
    using End = Index<131>;
    auto const end_at = [](std::size_t position) noexcept { return End::check(position).expect("an end of a run"); };
    // The set holds the positions 3, 70 and 128.  The end is outside, also in the middle of a word.
    CRUCIBLE_TEST_ASSERT(kTest, set.count_before(end_at(0)) == 0 && set.count_before(end_at(3)) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, set.count_before(end_at(4)) == 1 && set.count_before(end_at(64)) == 1);
    CRUCIBLE_TEST_ASSERT(kTest, set.count_before(end_at(70)) == 1 && set.count_before(end_at(71)) == 2);
    CRUCIBLE_TEST_ASSERT(kTest, set.count_before(end_at(128)) == 2 && set.count_before(end_at(130)) == 3);
    // The search takes no key, so a second one gives the same key.
    CRUCIBLE_TEST_ASSERT(kTest, set.lowest().expect("a key of the set").raw() == 3);
    CRUCIBLE_TEST_ASSERT(kTest, set.lowest().expect("a key of the set").raw() == 3 && count_of(set) == 3);
    // The search in a run finds a key at the start of the run and none at its end, over the words too.
    CRUCIBLE_TEST_ASSERT(kTest, set.first_in(index<3>(), end_at(4)).expect("a key of the run").raw() == 3);
    CRUCIBLE_TEST_ASSERT(kTest, set.first_in(index<4>(), end_at(130)).expect("a key of the run").raw() == 70);
    CRUCIBLE_TEST_ASSERT(kTest, set.first_in(index<71>(), end_at(129)).expect("a key of the run").raw() == 128);
    CRUCIBLE_TEST_ASSERT(kTest, set.first_in(index<4>(), end_at(70)).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, set.first_in(index<71>(), end_at(128)).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, set.first_in(index<70>(), end_at(3)).is_none() && count_of(set) == 3);
    CRUCIBLE_TEST_ASSERT(kTest, set.take_first_in(index<4>(), end_at(70)).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, set.take_first_in(index<4>(), end_at(4)).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, set.take_first_in(index<70>(), end_at(3)).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, set.take_first_in(index<0>(), end_at(130)).expect("a key of the run").raw() == 3);
    CRUCIBLE_TEST_ASSERT(kTest, set.take_first_in(index<4>(), end_at(71)).expect("a key of the run").raw() == 70);
    CRUCIBLE_TEST_ASSERT(kTest, set.lowest().expect("a key of the last word").raw() == 128);
    CRUCIBLE_TEST_ASSERT(kTest, set.take_first_in(index<0>(), end_at(130)).expect("a key of the run").raw() == 128);
    CRUCIBLE_TEST_ASSERT(kTest, set.lowest().is_none());
    CRUCIBLE_TEST_ASSERT(kTest, set.take_first_in(index<0>(), end_at(130)).is_none() && count_of(set) == 0);
    ::fixy::check::pass(kTest, "  take_first_in_a_run: PASSED\n");
}

// claim_first_absent puts the keys in the order of the positions, and gives
// no value for a full set, at a count that ends inside a word.
void test_claim_fills_the_set_in_order() {
    AtomicBitSet<70> set{};
    set.set(index<1>());
    CRUCIBLE_TEST_ASSERT(kTest, set.claim_first_absent().expect("a free key").raw() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, set.claim_first_absent().expect("a free key").raw() == 2);
    for (std::size_t claim = 3; claim < 70; ++claim) {
        CRUCIBLE_TEST_ASSERT(kTest, set.claim_first_absent().expect("a free key").raw() == claim);
    }
    CRUCIBLE_TEST_ASSERT(kTest, set.claim_first_absent().is_none() && count_of(set) == 70);
    ::fixy::check::pass(kTest, "  claim_fills_the_set_in_order: PASSED\n");
}

// The keys of an Id and of an enum take the same verbs.
void test_id_and_enum_keys() {
    AtomicBitSet<20, LaneId> lanes{};
    lanes.set(LaneId{std::uint16_t{7}});
    CRUCIBLE_TEST_ASSERT(kTest, lanes.test(LaneId{std::uint16_t{7}}) && !lanes.test(LaneId{std::uint16_t{8}}));
    CRUCIBLE_TEST_ASSERT(kTest, lanes.claim_first_absent().expect("a free lane") == LaneId{std::uint16_t{0}});
    AtomicBitSet<3, Hand> hands{};
    hands.set(Hand::right);
    CRUCIBLE_TEST_ASSERT(kTest, hands.claim_first_absent().expect("a free hand") == Hand::left);
    CRUCIBLE_TEST_ASSERT(kTest, hands.claim_first_absent().expect("a free hand") == Hand::middle);
    CRUCIBLE_TEST_ASSERT(kTest, hands.claim_first_absent().is_none() && hands.take(Hand::middle));
    ::fixy::check::pass(kTest, "  id_and_enum_keys: PASSED\n");
}

constexpr std::size_t kRaceKeys = 1000;

// Four threads claim the keys of one set until it is full.  A key that two
// threads claimed would count two times, so the sum of the claims is the
// count of the keys only when each key went to one thread.
void test_racing_claims_give_each_key_once() {
    AtomicBitSet<kRaceKeys> set{};
    auto const claimer_of = [&set]() noexcept {
        return [&set]() noexcept {
            std::uint64_t claims = 0;
            while (set.claim_first_absent().is_some())
                ++claims;
            return claims;
        };
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const claims = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, claimer_of(), claimer_of(),
                                                   claimer_of(), claimer_of())
                            .expect("the host starts the threads of the test");
    std::uint64_t const total = claims.at(::fixy::index<0>()) + claims.at(::fixy::index<1>())
                              + claims.at(::fixy::index<2>()) + claims.at(::fixy::index<3>());
    CRUCIBLE_TEST_ASSERT(kTest, total == kRaceKeys && count_of(set) == kRaceKeys);
    ::fixy::check::pass(kTest, "  racing_claims_give_each_key_once: PASSED\n");
}

// Four threads take the keys of one full set until it is empty, each from the
// first position.  The sum of the takes is the count of the keys only when each
// key went to one thread.
void test_racing_takes_give_each_key_once() {
    AtomicBitSet<kRaceKeys> set{};
    while (set.claim_first_absent().is_some()) {}
    auto const taker_of = [&set]() noexcept {
        return [&set]() noexcept {
            std::uint64_t takes = 0;
            Index<kRaceKeys + 1> const end = Index<kRaceKeys + 1>::check(kRaceKeys).expect("the end of the set");
            while (set.take_first_in(index<0>(), end).is_some())
                ++takes;
            return takes;
        };
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const takes =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, taker_of(), taker_of(), taker_of(), taker_of())
            .expect("the host starts the threads of the test");
    std::uint64_t const total = takes.at(::fixy::index<0>()) + takes.at(::fixy::index<1>())
                              + takes.at(::fixy::index<2>()) + takes.at(::fixy::index<3>());
    CRUCIBLE_TEST_ASSERT(kTest, total == kRaceKeys && count_of(set) == 0);
    ::fixy::check::pass(kTest, "  racing_takes_give_each_key_once: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_core_atomic_bit_set:\n");
    test_one_thread_verbs();
    test_take_first_in_a_run();
    test_claim_fills_the_set_in_order();
    test_id_and_enum_keys();
    test_racing_claims_give_each_key_once();
    test_racing_takes_give_each_key_once();
    ::fixy::check::pass(kTest, "test_core_atomic_bit_set: ALL PASSED\n");
    return 0;
}
