// Tests of RowsInFlight of crucible/RowsInFlight.h: the room for a work, the rows that come back,
// and the most rows that a sequence of works can have in flight.
//
// The model of the sequence is a queue of the rows of each work.  A taker sends each work that has
// room, and a giver ends the oldest one when the next work has none.  So the sequence meets the
// limit at many different sums, and each answer of the class must be the answer of the model.

#include <crucible/IterationDetector.h>
#include <crucible/RowsInFlight.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "foundation/philox_stream.h"

#include <cstdint>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

struct Taker final {};
struct Giver final {};
using Rows = crucible::RowsInFlight<Taker, Giver, crucible::WorkRowLimit>;

constexpr std::uint64_t kLongest = crucible::IterationDetector::MAX_PERIOD;

// Each work goes alone, also the longest one, and a second work goes only with room for both.
void test_a_work_alone_goes_at_each_size() {
    Rows rows{};
    CRUCIBLE_TEST_ASSERT(kTest, rows.has_room_for(Taker{}, kLongest));
    rows.take(Taker{}, kLongest);
    CRUCIBLE_TEST_ASSERT(kTest, !rows.has_room_for(Taker{}, 1));
    rows.give_back(Giver{}, kLongest);
    CRUCIBLE_TEST_ASSERT(kTest, rows.has_room_for(Taker{}, kLongest));

    rows.take(Taker{}, 1);
    CRUCIBLE_TEST_ASSERT(kTest, rows.has_room_for(Taker{}, Rows::kSharedRows - 1));
    CRUCIBLE_TEST_ASSERT(kTest, !rows.has_room_for(Taker{}, Rows::kSharedRows));
    rows.take(Taker{}, Rows::kSharedRows - 1);
    CRUCIBLE_TEST_ASSERT(kTest, !rows.has_room_for(Taker{}, 1));
    ::fixy::check::pass(kTest, "  test_a_work_alone_goes_at_each_size: PASSED\n");
}

// The class agrees with the model over many works, and the rows in flight stay at the limit of
// the type.
void test_a_sequence_of_works_agrees_with_the_model() {
    Rows rows{};
    crucible::test::PhiloxStream draws{std::uint64_t{17}};
    ::fixy::FixedArray<std::uint64_t, 64> works{};
    std::uint64_t oldest = 0;
    std::uint64_t next = 0;
    std::uint64_t in_flight = 0;
    std::uint64_t most = 0;
    std::uint64_t waits = 0;
    for (std::uint32_t turn = 0; turn < 20000; ++turn) {
        // Three works of four are short, and one can have each length.
        std::uint64_t const count = 1 + draws.below(turn % 4 == 0 ? kLongest : std::uint64_t{20000});
        while (true) {
            bool const has_place = next - oldest < works.size();
            bool const has_room = in_flight == 0 || in_flight + count <= Rows::kSharedRows;
            CRUCIBLE_TEST_ASSERT(kTest, rows.has_room_for(Taker{}, count) == has_room);
            if (has_place && has_room) break;
            ++waits;
            std::uint64_t const ended =
                works.at(::fixy::Index<64>::check(oldest % works.size()).expect("a remainder of the size"));
            rows.give_back(Giver{}, ended);
            in_flight -= ended;
            ++oldest;
        }
        rows.take(Taker{}, count);
        works.set(::fixy::Index<64>::check(next % works.size()).expect("a remainder of the size"), count);
        ++next;
        in_flight += count;
        most = ::fixy::max(most, in_flight);
    }
    CRUCIBLE_TEST_ASSERT(kTest, waits > 1000 && most > Rows::kSharedRows);
    CRUCIBLE_TEST_ASSERT(kTest, most <= Rows::most_rows.raw());
    ::fixy::check::pass(kTest, "  test_a_sequence_of_works_agrees_with_the_model: PASSED\n");
}

// A take with no room ends the process in each build.
void test_a_take_with_no_room_ends_the_process() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            Rows rows{};
            rows.take(Taker{}, kLongest);
            rows.take(Taker{}, 1);
        },
        "has_room_for(taker, rows)");
    ::fixy::check::pass(kTest, "  test_a_take_with_no_room_ends_the_process: PASSED\n");
}

// The door of the wait gives the stage a test that is true when the rows fit, and it asks for the context
// of a stage that names the limit among its cells.
struct WaitingStage final {
    using waits_on = ::fixy::concurrent::CellNames<crucible::WorkRowLimit>;
};
void test_a_wait_ends_when_the_rows_fit() {
    namespace eff = ::foundation::effects;
    auto const ctx =
        eff::testing::on_thread<::fixy::concurrent::stage_thread<WaitingStage>>(::fixy::BgLoadCtx{eff::testing::bg()});
    Rows rows{};
    rows.take(Taker{}, kLongest);
    std::uint32_t refused = 0;
    auto const wait = [&rows, &refused](auto const& has_room, Rows const& counted) noexcept {
        while (!has_room(counted)) {
            ++refused;
            rows.give_back(Giver{}, kLongest);
        }
    };
    rows.wait_for_room(ctx, Taker{}, 1, wait);
    CRUCIBLE_TEST_ASSERT(kTest, refused == 1);
    rows.wait_for_room(ctx, Taker{}, kLongest, wait);
    CRUCIBLE_TEST_ASSERT(kTest, refused == 1);
    ::fixy::check::pass(kTest, "  test_a_wait_ends_when_the_rows_fit: PASSED\n");
}

}  // namespace

int main() {
    test_a_work_alone_goes_at_each_size();
    test_a_sequence_of_works_agrees_with_the_model();
    test_a_take_with_no_room_ends_the_process();
    test_a_wait_ends_when_the_rows_fit();
    ::fixy::check::pass(kTest, "test_rows_in_flight: 4 groups, all passed\n");
    return 0;
}
