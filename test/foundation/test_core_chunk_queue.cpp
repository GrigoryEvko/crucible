// A ChunkQueue agrees with an oracle across random appends, writes, drops and
// clears, compares two runs of rows as a loop of reads does, gives each chunk
// back at the drop of its last row, and ends the process at a row that it does
// not hold.

#include <foundation/core/ChunkQueue.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "heap_call_counts.h"

#include <cstddef>
#include <cstdint>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

constexpr std::uint64_t kRows = 8;
using Queue = ::fixy::ChunkQueue<kRows, std::uint64_t, std::uint32_t>;

struct Row final {
    std::uint64_t wide = 0;
    std::uint32_t narrow = 0;
    std::uint32_t pad = 0;
};

// The rows of a queue by their positions, for a round of at most kMostRows
// appends after a clear.
constexpr std::uint64_t kMostRows = 2048;
struct Oracle final {
    ::fixy::FixedArray<Row, kMostRows> rows{};
    std::uint64_t first = 0;
    std::uint64_t end = 0;

    [[nodiscard]] static ::fixy::Index<kMostRows> place(std::uint64_t position) noexcept {
        return ::fixy::Index<kMostRows>::check(position).expect("a round has at most kMostRows rows");
    }
};

std::uint64_t next_random(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t mixed = state;
    mixed = (mixed ^ (mixed >> 30)) * 0xBF58476D1CE4E5B9ULL;
    mixed = (mixed ^ (mixed >> 27)) * 0x94D049BB133111EBULL;
    return mixed ^ (mixed >> 31);
}

// Each held row has the values of the oracle, and the queue holds a chunk for
// each chunk number from the oldest row to the newest one.
void expect_agreement(Queue const& queue, Oracle const& oracle) {
    CRUCIBLE_TEST_ASSERT(kTest, queue.first() == oracle.first && queue.end() == oracle.end);
    CRUCIBLE_TEST_ASSERT(kTest, queue.size() == oracle.end - oracle.first);
    CRUCIBLE_TEST_ASSERT(kTest, !queue.holds(oracle.end) && !queue.holds(oracle.first - 1));
    std::uint64_t chunks = oracle.first == oracle.end && oracle.end % kRows != 0 ? 1 : 0;
    for (std::uint64_t position = oracle.first; position < oracle.end; ++position) {
        Row const row = oracle.rows.at(Oracle::place(position));
        CRUCIBLE_TEST_ASSERT(kTest, queue.holds(position));
        // A hint for a held row changes no value.
        queue.prefetch_row<0, ::foundation::core::PrefetchAccess::read>(position);
        queue.prefetch_row<1, ::foundation::core::PrefetchAccess::write>(position);
        CRUCIBLE_TEST_ASSERT(kTest, queue.read<0>(position) == row.wide && queue.read<1>(position) == row.narrow);
        if (position == oracle.first || position % kRows == 0) ++chunks;
    }
    CRUCIBLE_TEST_ASSERT(kTest, queue.chunk_count() == chunks);
}

void test_agrees_with_an_oracle() {
    std::uint64_t state = 3;
    Queue queue{};
    for (std::uint32_t round = 0; round < 40; ++round) {
        Oracle oracle{};
        // The even rounds drop often, so the directory wraps with few chunks.
        std::uint64_t const drop_rate = round % 2 == 0 ? 3 : 60;
        while (oracle.end + 2 * kRows < kMostRows) {
            std::uint64_t const step = next_random(state) % 64;
            if (step < drop_rate) {
                oracle.first += next_random(state) % (oracle.end - oracle.first + 1);
                queue.drop_before(oracle.first);
                expect_agreement(queue, oracle);
            } else if (step == 63 && oracle.end % kRows == 0) {
                queue.append_chunk(kAlloc);
                oracle.end += kRows;
            } else if (step == 62 && oracle.end >= oracle.first + 2 * kRows) {
                // The second chunk of the queue, or the first one of a queue that
                // starts at an edge, is a whole one.
                std::uint64_t const start = (oracle.first + kRows - 1) / kRows * kRows;
                auto values = queue.read_chunk<0>(start);
                for (auto const place : values.indices()) {
                    Row row = oracle.rows.at(Oracle::place(start + place.raw()));
                    CRUCIBLE_TEST_ASSERT(kTest, values.at(place) == row.wide);
                    row.wide = next_random(state);
                    values.set(place, row.wide);
                    oracle.rows.set(Oracle::place(start + place.raw()), row);
                }
                queue.write_chunk<0>(start, values);
                expect_agreement(queue, oracle);
            } else if (step > 58 && oracle.first != oracle.end) {
                std::uint64_t const position = oracle.first + next_random(state) % (oracle.end - oracle.first);
                Row row = oracle.rows.at(Oracle::place(position));
                row.narrow = ::fixy::wrapping_narrow<std::uint32_t>(next_random(state));
                queue.write<1>(position, row.narrow);
                oracle.rows.set(Oracle::place(position), row);
            } else {
                Row const row{
                    .wide = next_random(state), .narrow = ::fixy::wrapping_narrow<std::uint32_t>(oracle.end), .pad = 0};
                queue.append(kAlloc, row.wide, row.narrow);
                oracle.rows.set(Oracle::place(oracle.end), row);
                ++oracle.end;
            }
        }
        expect_agreement(queue, oracle);
        queue.drop_before(oracle.first / 2);
        expect_agreement(queue, oracle);
        queue.clear();
        CRUCIBLE_TEST_ASSERT(kTest, queue.size() == 0 && queue.end() == 0 && queue.chunk_count() == 0);
    }
}

// Appends a row of random parts to a queue and to its oracle.
void append_random_row(Queue& queue, Oracle& oracle, std::uint64_t& state) {
    Row const row{.wide = next_random(state), .narrow = ::fixy::wrapping_narrow<std::uint32_t>(oracle.end), .pad = 0};
    queue.append(kAlloc, row.wide, row.narrow);
    oracle.rows.set(Oracle::place(oracle.end), row);
    ++oracle.end;
}

// A take of the front divides the rows between two queues.  Each of the two then
// lives on its own: it takes appends and drops, and it holds the rows of its
// oracle after each step.  The positions of the takes are random, and each eighth
// one is the first row, the end or the edge of a chunk.
void test_a_take_of_the_front_agrees_with_an_oracle() {
    std::uint64_t state = 11;
    std::uint64_t empty_fronts = 0;
    std::uint64_t whole_fronts = 0;
    std::uint64_t takes_at_an_edge = 0;
    for (std::uint32_t round = 0; round < 60; ++round) {
        Queue queue{};
        Oracle oracle{};
        while (oracle.end + 8 * kRows < kMostRows) {
            for (std::uint64_t count = next_random(state) % (6 * kRows); count != 0; --count)
                append_random_row(queue, oracle, state);
            oracle.first += next_random(state) % (oracle.end - oracle.first + 1) / 2;
            queue.drop_before(oracle.first);

            std::uint64_t position = oracle.first + next_random(state) % (oracle.end - oracle.first + 1);
            std::uint64_t const kind = next_random(state) % 24;
            if (kind == 0) position = oracle.first;
            if (kind == 1) position = oracle.end;
            if (kind == 2) position = ::fixy::max(oracle.first, position / kRows * kRows);
            if (position == oracle.first) ++empty_fronts;
            if (position == oracle.end) ++whole_fronts;
            if (position % kRows == 0) ++takes_at_an_edge;

            Queue front = queue.take_front(kAlloc, position);
            Oracle front_oracle = oracle;
            front_oracle.end = position;
            // The front of no row is the empty queue, which starts at 0.
            if (position == oracle.first) front_oracle = Oracle{};
            oracle.first = position;
            expect_agreement(front, front_oracle);
            expect_agreement(queue, oracle);

            for (std::uint64_t count = next_random(state) % (2 * kRows); count != 0; --count) {
                append_random_row(front, front_oracle, state);
                append_random_row(queue, oracle, state);
            }
            expect_agreement(front, front_oracle);
            front_oracle.first += next_random(state) % (front_oracle.end - front_oracle.first + 1);
            front.drop_before(front_oracle.first);
            expect_agreement(front, front_oracle);
            expect_agreement(queue, oracle);
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, empty_fronts > 20 && whole_fronts > 20 && takes_at_an_edge > 100);
}

void test_a_take_of_the_front_makes_at_most_one_chunk() {
    // A chunk of 4 MiB has no size class, so each of its takes is a call that the
    // wrappers of the test count.  A build can hold the take of a small directory
    // in line, and the wrappers then see no call for it.
    constexpr std::uint64_t kWide = std::uint64_t{1} << 19;
    ::fixy::ChunkQueue<kWide, std::uint64_t> queue{};
    for (std::uint64_t chunk = 0; chunk < 4; ++chunk)
        queue.append_chunk(kAlloc);
    queue.write<0>(kWide - 1, 5);
    queue.write<0>(3 * kWide + 1, 6);

    std::size_t const takes = ::crucible::test::heap_takes();
    CRUCIBLE_TEST_ASSERT(kTest, queue.take_front(kAlloc, 0).chunk_count() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, ::crucible::test::heap_takes() == takes);
    // At the edge of a chunk, the door makes the directory of the front alone.
    auto const at_an_edge = queue.take_front(kAlloc, kWide);
    std::size_t const takes_at_the_edge = ::crucible::test::heap_takes() - takes;
    CRUCIBLE_TEST_ASSERT(kTest, takes_at_the_edge <= 1);
    CRUCIBLE_TEST_ASSERT(kTest, at_an_edge.chunk_count() == 1 && queue.chunk_count() == 3);
    CRUCIBLE_TEST_ASSERT(kTest, at_an_edge.read<0>(kWide - 1) == 5);
    // Inside a chunk, it makes one chunk more.
    auto const inside = queue.take_front(kAlloc, 3 * kWide + 1);
    CRUCIBLE_TEST_ASSERT(kTest, ::crucible::test::heap_takes() == takes + 2 * takes_at_the_edge + 1);
    CRUCIBLE_TEST_ASSERT(kTest, inside.chunk_count() == 3 && queue.chunk_count() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, queue.first() == inside.end() && queue.read<0>(3 * kWide + 1) == 6);
    ::crucible::test::require_one_allocator(kTest);
}

void test_rows_match_as_a_loop_of_reads() {
    // The rows repeat with the period 13, and one row differs.  So two runs match
    // exactly when their distance is a multiple of 13 and one place of neither run
    // is the row that differs.
    constexpr std::uint64_t kEnd = 130;
    constexpr std::uint64_t kFrom = 3;
    auto const is_equal = [](std::uint64_t left, std::uint64_t right) noexcept { return left == right; };
    for (std::uint64_t different = kFrom; different < kEnd; different += 5) {
        Queue queue{};
        for (std::uint64_t n = 0; n < kEnd; ++n)
            queue.append(kAlloc, n == different ? 99 : n % 13, 0);
        queue.drop_before(kFrom);
        for (std::uint64_t left = kFrom; left < 40; left += 3) {
            for (std::uint64_t const distance : ::fixy::FixedArray<std::uint64_t, 4>{0, 5, 13, 52}) {
                std::uint64_t const right = left + distance;
                bool is_each_equal = true;
                for (std::uint64_t count = 0; right + count <= kEnd; ++count) {
                    CRUCIBLE_TEST_ASSERT(kTest, queue.do_rows_match<0>(left, right, count, is_equal) == is_each_equal);
                    if (right + count == kEnd) break;
                    is_each_equal = is_each_equal && queue.read<0>(left + count) == queue.read<0>(right + count);
                }
            }
        }
    }
}

void test_a_chunk_goes_back_at_the_drop_of_its_last_row() {
    // A chunk of 4 MiB has no size class, so each of its takes and gives is a call
    // that the wrappers of the test count.
    constexpr std::uint64_t kWide = std::uint64_t{1} << 19;
    std::size_t const gives_before = ::crucible::test::heap_gives();
    {
        ::fixy::ChunkQueue<kWide, std::uint64_t> queue{};
        CRUCIBLE_TEST_ASSERT(kTest, ::crucible::test::heap_gives() == gives_before);
        queue.append_chunk(kAlloc);
        queue.append_chunk(kAlloc);
        queue.append(kAlloc, 7);
        std::size_t const gives = ::crucible::test::heap_gives();
        std::size_t const takes = ::crucible::test::heap_takes();
        queue.drop_before(kWide - 1);
        CRUCIBLE_TEST_ASSERT(kTest, ::crucible::test::heap_gives() == gives && queue.chunk_count() == 3);
        queue.drop_before(kWide);
        CRUCIBLE_TEST_ASSERT(kTest, ::crucible::test::heap_gives() == gives + 1 && queue.chunk_count() == 2);
        queue.drop_before(2 * kWide + 1);
        CRUCIBLE_TEST_ASSERT(kTest, ::crucible::test::heap_gives() == gives + 2 && queue.chunk_count() == 1);
        // The queue is empty in the middle of a chunk, so the next row goes there.
        queue.append(kAlloc, 8);
        CRUCIBLE_TEST_ASSERT(kTest, queue.read<0>(2 * kWide + 1) == 8);
        CRUCIBLE_TEST_ASSERT(kTest, ::crucible::test::heap_takes() == takes);
        queue.clear();
        CRUCIBLE_TEST_ASSERT(kTest, ::crucible::test::heap_gives() == gives + 3);
        queue.append(kAlloc, 9);
        CRUCIBLE_TEST_ASSERT(kTest, queue.read<0>(0) == 9 && ::crucible::test::heap_takes() == takes + 1);
    }
    ::crucible::test::require_one_allocator(kTest);
}

void test_a_row_that_is_not_held_ends_the_process() {
    // A queue of the rows 9 to 19.
    auto const fill = [](Queue& queue) noexcept {
        for (std::uint64_t n = 0; n < 20; ++n)
            queue.append(kAlloc, n, 0);
        queue.drop_before(9);
    };
    auto const expect_end = [&fill](auto use, ::fixy::TextView text) {
        ::fixy::check::expect_dies(
            kTest,
            [&fill, use] noexcept {
                Queue queue{};
                fill(queue);
                use(queue);
            },
            text);
    };
    expect_end([](Queue& queue) noexcept { static_cast<void>(queue.read<0>(8)); }, "holds(position)");
    expect_end([](Queue& queue) noexcept { static_cast<void>(queue.read<0>(20)); }, "holds(position)");
    expect_end([](Queue& queue) noexcept { queue.prefetch_row<0, ::foundation::core::PrefetchAccess::read>(8); },
               "holds(position)");
    expect_end([](Queue& queue) noexcept { queue.prefetch_row<1, ::foundation::core::PrefetchAccess::write>(20); },
               "holds(position)");
    expect_end([](Queue& queue) noexcept { queue.write<1>(20, 1); }, "holds(position)");
    expect_end([](Queue& queue) noexcept { queue.write<1>(~std::uint64_t{0}, 1); }, "holds(position)");
    expect_end([](Queue& queue) noexcept { queue.drop_before(21); }, "position <= end_");
    expect_end([](Queue& queue) noexcept { static_cast<void>(queue.take_front(kAlloc, 8).size()); },
               "position - first_ <= size()");
    expect_end([](Queue& queue) noexcept { static_cast<void>(queue.take_front(kAlloc, 21).size()); },
               "position - first_ <= size()");
    expect_end([](Queue& queue) noexcept { queue.append_chunk(kAlloc); }, "(end_ & (N - 1)) == 0");
    // The chunk from 8 lost its first row, the chunk from 16 is not full, and 10
    // starts no chunk.
    expect_end([](Queue& queue) noexcept { static_cast<void>(queue.read_chunk<0>(8)); }, "position % N == 0");
    expect_end([](Queue& queue) noexcept { queue.write_chunk<1>(16, {}); }, "position % N == 0");
    expect_end([](Queue& queue) noexcept { static_cast<void>(queue.read_chunk<0>(10)); }, "position % N == 0");
    constexpr auto kIsEqual = [](std::uint64_t left, std::uint64_t right) noexcept { return left == right; };
    expect_end([](Queue& queue) noexcept { static_cast<void>(queue.do_rows_match<0>(9, 10, 11, kIsEqual)); },
               "holds(left + (count - 1))");
    expect_end([](Queue& queue) noexcept { static_cast<void>(queue.do_rows_match<0>(8, 10, 2, kIsEqual)); },
               "holds(left)");
}

}  // namespace

int main() {
    test_agrees_with_an_oracle();
    test_a_take_of_the_front_agrees_with_an_oracle();
    test_a_take_of_the_front_makes_at_most_one_chunk();
    test_rows_match_as_a_loop_of_reads();
    test_a_chunk_goes_back_at_the_drop_of_its_last_row();
    test_a_row_that_is_not_held_ends_the_process();
    ::fixy::check::pass(kTest, "test_core_chunk_queue: passed\n");
    return 0;
}
