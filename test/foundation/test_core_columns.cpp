// Tests of the columns of the Region family: the mint of a HeapColumns, the
// rows of a scope, the row write, and the append and the fill door of a
// FixedColumns.  The model gives the row at each position, and each read of
// the columns agrees with it.

#include <foundation/core/Columns.h>

#include "limited_child.h"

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

using ::foundation::alloc::AllocError;
using ::foundation::core::Atomic;
using ::foundation::core::ByteCount;
using ::foundation::core::ElementCount;
using ::foundation::core::FixedColumns;
using ::foundation::core::Full;
using ::foundation::core::HeapColumns;
using ::foundation::core::Index;
using ::foundation::core::index;
using ::foundation::core::mint_heap_columns;
using ::foundation::core::mint_heap_columns_in_runs;
using ::foundation::core::Record;
using ::foundation::core::take_prefix_up_to;
using ::foundation::core::try_mint_heap_columns;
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

// The init of the part I of the row of the model at a position.
template <std::size_t I>
inline constexpr auto model_part = [](std::size_t position) noexcept {
    Row const row = model_row(position);
    return auto{row.at(index<I>())};
};

// The columns of the first count rows of the model.
[[nodiscard]] HeapColumns<std::uint64_t, std::uint32_t, std::uint8_t> build_model_columns(std::size_t count) {
    return mint_heap_columns(::foundation::effects::testing::test().alloc, ElementCount{count}, model_part<0>,
                             model_part<1>, model_part<2>);
}

// The mint calls each init one time for each position, for each count from 0
// to 40, and each column holds the part of its row.  The order of the calls
// is the stated order: each position of the first column, then each position
// of the second column, and then of the third.  An init only reads, so the
// inits count their calls in an atomic cell, which two threads can write.
void test_mint_calls_each_init_once_in_column_order() {
    for (std::size_t count = 0; count <= 40; ++count) {
        Atomic<std::size_t> calls{0};
        Atomic<std::size_t> calls_out_of_order{0};
        auto const counted = [&calls, &calls_out_of_order, count]<std::size_t I>(::foundation::core::StaticIndex<I>) {
            return [&calls, &calls_out_of_order, count](std::size_t position) noexcept {
                std::size_t const turn = calls.fetch_add_acq_rel(1);
                if (turn != I * count + position) {
                    static_cast<void>(calls_out_of_order.fetch_add_acq_rel(1));
                }
                return model_part<I>(position);
            };
        };
        auto const columns = mint_heap_columns(::foundation::effects::testing::test().alloc, ElementCount{count},
                                               counted(index<0>()), counted(index<1>()), counted(index<2>()));
        CRUCIBLE_TEST_ASSERT(kTest, calls.load_acquire() == 3 * count && calls_out_of_order.load_acquire() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, columns.size() == count);
        CRUCIBLE_TEST_ASSERT(kTest, holds_model_rows(columns));
    }
}

// The mint in runs gives the rows of the plain mint for each count from 0 to 40.
// Each call of after_run gets the count of the rows that stand in each column,
// one run more than the call before it, and the last call gets the count.  No
// init reads a position that a call of after_run ended, so a caller can free it.
void test_mint_in_runs_reads_no_row_after_its_run() {
    constexpr std::size_t kRun = 8;
    for (std::size_t count = 0; count <= 40; ++count) {
        Atomic<std::size_t> ended{0};
        Atomic<std::size_t> calls{0};
        Atomic<std::size_t> reads_outside_the_run{0};
        auto const checked = [&ended, &calls,
                              &reads_outside_the_run]<std::size_t I>(::foundation::core::StaticIndex<I>) {
            return [&ended, &calls, &reads_outside_the_run](std::size_t position) noexcept {
                std::size_t const begin = ended.load_acquire();
                static_cast<void>(calls.fetch_add_acq_rel(1));
                if (position < begin || position >= begin + kRun)
                    static_cast<void>(reads_outside_the_run.fetch_add_acq_rel(1));
                return model_part<I>(position);
            };
        };
        std::size_t runs = 0;
        auto const end_run = [&ended, &calls, &runs, count](std::size_t end) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, end == ::fixy::min(ended.load_acquire() + kRun, count));
            CRUCIBLE_TEST_ASSERT(kTest, calls.load_acquire() == 3 * end);
            ended.store_release(end);
            ++runs;
        };
        auto const columns =
            mint_heap_columns_in_runs<kRun>(::foundation::effects::testing::test().alloc, ElementCount{count}, end_run,
                                            checked(index<0>()), checked(index<1>()), checked(index<2>()));
        CRUCIBLE_TEST_ASSERT(kTest, runs == (count + kRun - 1) / kRun && ended.load_acquire() == count);
        CRUCIBLE_TEST_ASSERT(kTest, calls.load_acquire() == 3 * count && reads_outside_the_run.load_acquire() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, columns.size() == count && holds_model_rows(columns));
    }
}

// An element that counts each move of an object of its type.  The mint builds
// each element from the value that its init gives, in its place, so no
// element moves.
class Placed final {
    std::uint32_t value_ = 0;

public:
    static inline Atomic<std::size_t> moves{0};

    constexpr explicit Placed(std::uint32_t value) noexcept : value_{value} {}
    Placed(Placed&& other) noexcept : value_{other.value_} { static_cast<void>(moves.fetch_add_acq_rel(1)); }
    Placed& operator=(Placed&& other) noexcept {
        value_ = other.value_;
        static_cast<void>(moves.fetch_add_acq_rel(1));
        return *this;
    }
    Placed(Placed const&) = delete("the element of the test only moves");
    Placed& operator=(Placed const&) = delete("the element of the test only moves");
    ~Placed() = default;
    [[nodiscard]] constexpr std::uint32_t value() const noexcept { return value_; }
};

void test_mint_builds_each_element_in_place() {
    std::size_t const moves_before = Placed::moves.load_acquire();
    auto const columns = mint_heap_columns(
        ::foundation::effects::testing::test().alloc, ElementCount{17},
        [](std::size_t position) noexcept { return Placed{static_cast<std::uint32_t>(position + 5)}; },
        [](std::size_t position) noexcept { return std::uint64_t{position}; });
    CRUCIBLE_TEST_ASSERT(kTest, Placed::moves.load_acquire() == moves_before);
    bool const is_each = with_rows(columns.view(), [](auto rows) noexcept {
        bool is_equal = rows.size() == 17;
        for (auto const row : rows.rows()) {
            is_equal = is_equal && rows.at(index<0>(), row).value() == rows.at(index<1>(), row) + 5;
        }
        return is_equal;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_each);
}

// The try mint builds the rows of the plain mint, for each count from 0 to
// 40.
void test_try_mint_builds_the_rows_of_the_plain_mint() {
    for (std::size_t count = 0; count <= 40; ++count) {
        auto taken = try_mint_heap_columns(::foundation::effects::testing::test().alloc, ElementCount{count},
                                           model_part<0>, model_part<1>, model_part<2>);
        CRUCIBLE_TEST_ASSERT(kTest, taken.is_ok());
        auto const columns = std::move(taken).expect("the host gives the storage of 40 rows");
        CRUCIBLE_TEST_ASSERT(kTest, columns.size() == count);
        CRUCIBLE_TEST_ASSERT(kTest, holds_model_rows(columns));
    }
}

// An element of 128 KiB.  kWideRows elements of it pass kMaxBlockBytes, and
// kWideRows elements of one byte take 16 MiB.
struct Wide {
    ::foundation::core::FixedArray<std::byte, std::size_t{1} << 17> bytes{};
};
constexpr std::size_t kWideRows = std::size_t{1} << 24;

// A later column whose bytes pass kMaxBlockBytes refuses the mint with
// layout_too_large, before the allocation of that column.  The first column
// took its storage, and it gives the storage back: a leak of it shows in
// LeakSanitizer at the end of the test.  The refusal comes before the first
// call of an init, so no element starts and no owner holds a part of the
// columns.  The inits count their calls in an atomic cell.
void test_refused_later_column_gives_back_the_earlier() {
    Atomic<std::size_t> calls{0};
    auto const taken = try_mint_heap_columns(
        ::foundation::effects::testing::test().alloc, ElementCount{kWideRows},
        [&calls](std::size_t position) noexcept {
            static_cast<void>(calls.fetch_add_acq_rel(1));
            return static_cast<std::uint8_t>(position & 0xFFu);
        },
        [&calls](std::size_t /*position*/) noexcept {
            static_cast<void>(calls.fetch_add_acq_rel(1));
            return Wide{};
        });
    CRUCIBLE_TEST_ASSERT(
        kTest, taken.is_err_and([](AllocError error) noexcept { return error == AllocError::layout_too_large; }));
    CRUCIBLE_TEST_ASSERT(kTest, calls.load_acquire() == 0);
}

// The room of the child of a refused column, and the count of its rows: the
// first column takes 16 MiB, and the second column takes 128 MiB.
constexpr std::size_t kColumnRoomBytes = std::size_t{64} << 20;
constexpr std::size_t kRoomlessRows = std::size_t{1} << 24;

// A later column that the host cannot hold refuses the mint with
// out_of_memory, and the process goes on.  The mint runs in a child under an
// address-space limit of kColumnRoomBytes (limited_child.h), and the child
// exits with the code 0.  No init runs.
void test_column_past_the_room_refuses_the_mint(::fixy::TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report =
        crucible::test::run_under_limit(test, ByteCount{kColumnRoomBytes}, [] noexcept {
            Atomic<std::size_t> calls{0};
            auto const taken = try_mint_heap_columns(
                ::foundation::effects::testing::test().alloc, ElementCount{kRoomlessRows},
                [&calls](std::size_t position) noexcept {
                    static_cast<void>(calls.fetch_add_acq_rel(1));
                    return static_cast<std::uint8_t>(position & 0xFFu);
                },
                [&calls](std::size_t position) noexcept {
                    static_cast<void>(calls.fetch_add_acq_rel(1));
                    return std::uint64_t{position};
                });
            CRUCIBLE_TEST_ASSERT(
                kTest, taken.is_err_and([](AllocError error) noexcept { return error == AllocError::out_of_memory; }));
            CRUCIBLE_TEST_ASSERT(kTest, calls.load_acquire() == 0);
        });
    crucible::test::require_clean_exit(test, report);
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
    auto const columns = build_model_columns(100);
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
    auto columns = build_model_columns(10);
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
// its init, so it needs no default value.
class Token final {
    std::uint32_t value_ = 0;

public:
    constexpr explicit Token(std::uint32_t value) noexcept : value_{value} {}
    Token() = delete("a token holds the value of its row");
    [[nodiscard]] constexpr std::uint32_t value() const noexcept { return value_; }
};

void test_column_of_no_default_value() {
    auto const columns = mint_heap_columns(
        ::foundation::effects::testing::test().alloc, ElementCount{6},
        [](std::size_t position) noexcept { return Token{static_cast<std::uint32_t>(position * 2)}; },
        [](std::size_t position) noexcept { return std::uint64_t{position}; });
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
    auto const columns = build_model_columns(5);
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
        columns.append(std::uint64_t{turn} + 100, turn)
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
        Row const row = model_row(position);
        CRUCIBLE_TEST_ASSERT(kTest, columns.append(row.at(index<0>()), row.at(index<1>()), row.at(index<2>())).is_ok());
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
            heap = build_model_columns(rows.size());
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
    static_cast<void>(columns.append(std::uint64_t{1}, std::uint32_t{1}));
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
            auto columns = build_model_columns(3);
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
    test_mint_calls_each_init_once_in_column_order();
    test_mint_in_runs_reads_no_row_after_its_run();
    test_mint_builds_each_element_in_place();
    test_try_mint_builds_the_rows_of_the_plain_mint();
    test_refused_later_column_gives_back_the_earlier();
    test_column_past_the_room_refuses_the_mint(test);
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
