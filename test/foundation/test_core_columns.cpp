// Tests of the columns of the Region family: the mint of a HeapColumns, the
// rows of a scope, the row write, and the append and the fill door of a
// FixedColumns.  The model gives the row at each position, and each read of
// the columns agrees with it.

#include <foundation/core/Columns.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using ::foundation::core::FixedColumns;
using ::foundation::core::Full;
using ::foundation::core::HeapColumns;
using ::foundation::core::Index;
using ::foundation::core::index;
using ::foundation::core::mint_heap_columns;
using ::foundation::core::Record;
using ::foundation::core::take_prefix_up_to;
using ::foundation::core::with_rows;

using Row = Record<std::uint64_t, std::uint32_t, std::uint8_t>;

// The row of the model at a position.
[[nodiscard]] constexpr Row model_row(std::size_t position) noexcept {
    return {std::uint64_t{position} * 3 + 1, static_cast<std::uint32_t>(position ^ 0x55u),
            static_cast<std::uint8_t>(position & 0xFFu)};
}

// True when the rows of columns are the rows of the model, in order.
[[nodiscard]] bool holds_model_rows(HeapColumns<std::uint64_t, std::uint32_t, std::uint8_t> const& columns) {
    return with_rows(columns.view(), [](auto rows) noexcept {
        std::size_t position = 0;
        bool is_equal = true;
        for (auto const row : rows.rows()) {
            Row const expected = model_row(position);
            is_equal = is_equal && rows.at(index<0>(), row) == expected.at(index<0>())
                    && rows.at(index<1>(), row) == expected.at(index<1>())
                    && rows.at(index<2>(), row) == expected.at(index<2>());
            ++position;
        }
        return is_equal && position == rows.size();
    });
}

// The mint calls fill one time for each row, in the order of the positions,
// for each count from 0 to 40, and each column holds the part of its row.
void test_mint_builds_each_row_once() {
    for (std::size_t count = 0; count <= 40; ++count) {
        std::size_t calls = 0;
        std::size_t next = 0;
        bool is_in_order = true;
        auto const columns = mint_heap_columns(::foundation::effects::testing::test().alloc, count,
                                               [&calls, &next, &is_in_order](std::size_t position) noexcept {
                                                   ++calls;
                                                   is_in_order = is_in_order && position == next;
                                                   next = position + 1;
                                                   return model_row(position);
                                               });
        CRUCIBLE_TEST_ASSERT(kTest, calls == count && is_in_order);
        CRUCIBLE_TEST_ASSERT(kTest, columns.size() == count);
        CRUCIBLE_TEST_ASSERT(kTest, holds_model_rows(columns));
    }
}

// The default columns and a mint of no row hold no row: the loop of the rows
// takes no turn, and no raw row is a row of the scope.
void test_columns_of_no_row() {
    HeapColumns<std::uint64_t, std::uint32_t> const empty{};
    std::size_t const turns = with_rows(empty.view(), [](auto rows) noexcept {
        std::size_t count = 0;
        for ([[maybe_unused]] auto const row : rows.rows()) {
            ++count;
        }
        return rows.try_row(0).is_none() && rows.size() == 0 ? count : std::size_t{1};
    });
    CRUCIBLE_TEST_ASSERT(kTest, turns == 0 && empty.size() == 0);
}

// try_row gives a row for each raw number below the count, and no value at
// the count and past it.  One row of the scope reads each column.
void test_try_row_bounds_the_rows() {
    auto const columns = mint_heap_columns(::foundation::effects::testing::test().alloc, 100,
                                           [](std::size_t position) noexcept { return model_row(position); });
    bool const is_bounded = with_rows(columns.view(), [](auto rows) noexcept {
        bool const is_inside = rows.try_row(0).is_some() && rows.try_row(99).is_some();
        bool const is_outside = rows.try_row(100).is_none() && rows.try_row(1000).is_none();
        bool const reads_last = rows.try_row(99).match(
            [&rows](auto row) noexcept {
                Row const expected = model_row(99);
                return rows.at(index<0>(), row) == expected.at(index<0>())
                    && rows.at(index<2>(), row) == expected.at(index<2>());
            },
            [] noexcept { return false; });
        return is_inside && is_outside && reads_last && rows.column(index<1>()).size() == 100;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_bounded);
}

// set_row writes each column of one row, and the other rows keep their
// values.  A move takes each column.
void test_set_row_writes_each_column() {
    auto columns = mint_heap_columns(::foundation::effects::testing::test().alloc, 10,
                                     [](std::size_t position) noexcept { return model_row(position); });
    columns.set_row(4, std::uint64_t{7000}, std::uint32_t{77}, std::uint8_t{7});
    auto const moved = std::move(columns);
    bool const is_written = with_rows(moved.view(), [](auto rows) noexcept {
        bool is_equal = true;
        for (auto const row : rows.rows()) {
            Row const expected =
                row.raw() == 4 ? Row{std::uint64_t{7000}, std::uint32_t{77}, std::uint8_t{7}} : model_row(row.raw());
            is_equal = is_equal && rows.at(index<0>(), row) == expected.at(index<0>())
                    && rows.at(index<1>(), row) == expected.at(index<1>())
                    && rows.at(index<2>(), row) == expected.at(index<2>());
        }
        return is_equal && rows.size() == 10;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_written);
}

// An element with no default constructor: the mint builds each element from
// its row, so it needs no default value.
class Token final {
    std::uint32_t value_ = 0;

public:
    constexpr explicit Token(std::uint32_t value) noexcept : value_{value} {}
    Token() = delete("a token holds the value of its row");
    [[nodiscard]] constexpr std::uint32_t value() const noexcept { return value_; }
};

void test_column_of_no_default_value() {
    auto const columns =
        mint_heap_columns(::foundation::effects::testing::test().alloc, 6, [](std::size_t position) noexcept {
            return Record<Token, std::uint64_t>{Token{static_cast<std::uint32_t>(position * 2)}, position};
        });
    bool const is_each = with_rows(columns.view(), [](auto rows) noexcept {
        bool is_equal = true;
        for (auto const row : rows.rows()) {
            is_equal = is_equal && rows.at(index<0>(), row).value() == rows.at(index<1>(), row) * 2;
        }
        return is_equal;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_each && columns.size() == 6);
}

// A value that only moves, so a parameter that takes it by an rvalue reference
// binds only to an argument that the door gives as an rvalue.
struct MovedToken final {
    std::uint64_t value = 0;
    constexpr explicit MovedToken(std::uint64_t given) noexcept : value{given} {}
    MovedToken(MovedToken&&) noexcept = default;
    MovedToken& operator=(MovedToken&&) noexcept = default;
    MovedToken(MovedToken const&) = delete("a token of the test only moves");
    MovedToken& operator=(MovedToken const&) = delete("a token of the test only moves");
    ~MovedToken() = default;
};

// with_rows gives each argument to the body with its value category: the body
// writes an lvalue of its caller, takes an rvalue by an rvalue reference, and
// reads a temporary through a const reference.
void test_rows_take_arguments() {
    auto const columns = mint_heap_columns(::foundation::effects::testing::test().alloc, 5,
                                           [](std::size_t position) noexcept { return model_row(position); });
    std::size_t visits = 0;
    std::uint64_t const total = with_rows(
        columns.view(),
        [](auto rows, std::size_t& count, MovedToken&& token, std::uint64_t const& base) noexcept {
            for ([[maybe_unused]] auto const row : rows.rows()) {
                ++count;
            }
            MovedToken const taken{std::move(token)};
            return taken.value + base + rows.size();
        },
        visits, MovedToken{7}, std::uint64_t{100});
    CRUCIBLE_TEST_ASSERT(kTest, visits == 5 && total == 7 + 100 + 5);
}

// append fills the rows in order and gives the index of each, and a full set
// of columns gives Full.  The view holds the filled rows alone, so a row past
// the count is no row of the scope.
void test_fixed_append_and_full() {
    FixedColumns<4, std::uint64_t, std::uint32_t> columns{};
    std::size_t refusals = 0;
    for (std::uint32_t turn = 0; turn < 6; ++turn) {
        columns.append({std::uint64_t{turn} + 100, turn})
            .match([turn](Index<4> at) noexcept { CRUCIBLE_TEST_ASSERT(kTest, at.raw() == turn); },
                   [&refusals](Full<Record<std::uint64_t, std::uint32_t>>) noexcept { ++refusals; });
    }
    CRUCIBLE_TEST_ASSERT(kTest, refusals == 2 && columns.size() == 4);
    bool const is_each = with_rows(columns.view(), [](auto rows) noexcept {
        bool is_equal = rows.size() == 4 && rows.try_row(4).is_none();
        for (auto const row : rows.rows()) {
            is_equal = is_equal && rows.at(index<0>(), row) == row.raw() + 100 && rows.at(index<1>(), row) == row.raw();
        }
        return is_equal;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_each);
}

// The owner form of with_rows reads the rows of a FixedColumns.  A FixedColumns
// moves its storage to no other object and takes no row away, so the door
// admits an argument that writes a HeapColumns of the same types, which the
// view form refuses, and the body gives that HeapColumns new storage while it
// reads the rows.  The columns come to the body as const, and the scope keeps
// its count.
void test_fixed_rows_take_a_columns_writer() {
    using Columns = FixedColumns<4, std::uint64_t, std::uint32_t, std::uint8_t>;
    using Heap = HeapColumns<std::uint64_t, std::uint32_t, std::uint8_t>;
    Columns columns{};
    for (std::size_t position = 0; position < 3; ++position) {
        CRUCIBLE_TEST_ASSERT(kTest, columns.append(model_row(position)).is_ok());
    }
    Heap written{};
    Columns const& read_only = columns;
    std::size_t const matched = with_rows(
        columns,
        [](auto rows, Heap& heap, Columns const& same) noexcept {
            std::size_t found = 0;
            for (auto const row : rows.rows()) {
                Row const model = model_row(row.raw());
                bool const is_model = rows.at(index<0>(), row) == model.at(index<0>())
                                   && rows.at(index<1>(), row) == model.at(index<1>())
                                   && rows.at(index<2>(), row) == model.at(index<2>());
                found += is_model ? 1 : 0;
            }
            heap = mint_heap_columns(::foundation::effects::testing::test().alloc, rows.size(),
                                     [](std::size_t position) noexcept { return model_row(position); });
            return same.size() == rows.size() ? found : std::size_t{0};
        },
        written, read_only);
    CRUCIBLE_TEST_ASSERT(kTest, matched == 3 && written.size() == 3 && columns.size() == 3);
}

// The fill door lends the free tail of each column, and the count grows by
// the prefix that the body gives back.  A second fill starts after the
// first, and a fill of full columns lends empty tails.
void test_fixed_fill_tail() {
    FixedColumns<8, std::uint64_t, std::uint32_t> columns{};
    static_cast<void>(columns.append({std::uint64_t{1}, std::uint32_t{1}}));
    auto const write_three = [](auto first, auto second) noexcept {
        std::uint64_t value = 10;
        for (auto& element : first) {
            element = value;
            ++value;
        }
        std::uint32_t mark = 20;
        for (auto& element : second) {
            element = mark;
            ++mark;
        }
        return take_prefix_up_to(std::move(first), 3);
    };
    std::size_t const first_added = columns.fill_tail(write_three);
    CRUCIBLE_TEST_ASSERT(kTest, first_added == 3 && columns.size() == 4);
    std::size_t const second_added = columns.fill_tail([](auto first, auto second) noexcept {
        bool const is_tail = first.size() == 4 && second.size() == 4;
        return take_prefix_up_to(std::move(first), is_tail ? std::size_t{4} : std::size_t{0});
    });
    CRUCIBLE_TEST_ASSERT(kTest, second_added == 4 && columns.size() == 8);
    std::size_t const third_added =
        columns.fill_tail([](auto first, auto /*second*/) noexcept { return take_prefix_up_to(std::move(first), 3); });
    CRUCIBLE_TEST_ASSERT(kTest, third_added == 0 && columns.size() == 8);
    bool const is_each = with_rows(columns.view(), [](auto rows) noexcept {
        std::size_t const at = 2;
        return rows.try_row(at).match(
            [&rows](auto row) noexcept { return rows.at(index<0>(), row) == 11 && rows.at(index<1>(), row) == 21; },
            [] noexcept { return false; });
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_each);
}

// A row write past the count, and a fill whose body gives back a part of the
// tail that does not start at the first free row, end the process.  Each one
// runs in a child through expect_dies of the Check family.
void test_refusals_abort(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            auto columns = mint_heap_columns(::foundation::effects::testing::test().alloc, 3,
                                             [](std::size_t position) noexcept { return model_row(position); });
            columns.set_row(3, std::uint64_t{0}, std::uint32_t{0}, std::uint8_t{0});
        },
        ::fixy::TextView{"foundation: fatal: a row write at the position 3 of columns of 3 rows"});
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            FixedColumns<8, std::uint64_t, std::uint32_t> columns{};
            static_cast<void>(columns.fill_tail([](auto first, auto /*second*/) noexcept {
                auto [head, rest] = ::foundation::core::split_at(std::move(first), 2).expect("two elements fit");
                return std::move(rest);
            }));
        },
        ::fixy::TextView{"foundation: fatal: the body of a fill gave back a part of the tail that does not start at "
                         "the first free row: give take_prefix_up_to(std::move(tail), count)"});
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_mint_builds_each_row_once();
    test_columns_of_no_row();
    test_try_row_bounds_the_rows();
    test_set_row_writes_each_column();
    test_column_of_no_default_value();
    test_rows_take_arguments();
    test_fixed_append_and_full();
    test_fixed_rows_take_a_columns_writer();
    test_fixed_fill_tail();
    test_refusals_abort(test);
    ::fixy::check::pass(kTest, "test_core_columns: all tests passed\n");
    return 0;
}
