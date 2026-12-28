// Tests of the branded scope of the Region family: index, at, indices,
// enumerate and parallel of the BrandedView that mint_branded_scope gives its
// body, and the writes of the BrandedViewMut of a scope over a ViewMut.  The
// properties of fixy/check/Property.h compare the scope with the reads of the
// same run through a proven Index of the array, and shrink a failure to a small
// run and a small window.

#include <foundation/core/Branded.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/effects/Effect.h>

#include "property_main.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::FixedArray;
using ::foundation::core::Index;
using ::foundation::core::mint_branded_scope;
using ::foundation::core::View;

constexpr std::size_t run_size = 64;

using Run = FixedArray<std::uint64_t, run_size>;

[[nodiscard]] ::foundation::effects::Alloc allocation() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

// The element at a position below the size of the run.
[[nodiscard]] std::uint64_t element_at(Run const& run, std::size_t position) {
    return run.at(Index<run_size>::check(position).expect("the position is below the size of the run"));
}

void test_scope_reads_each_element() {
    auto values = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 6>,
                                                 ::foundation::core::FixedArray<int, 6>{1, 2, 3, 4, 5, 6});
    int const total = values.with_mut([](auto run) noexcept {
        View<int const> const tail = run.view().window(2, 4).expect("four elements fit");
        return mint_branded_scope(tail, [&run](auto view) noexcept {
            int sum = 0;
            for (auto const index : view.indices()) {
                sum += view.at(index);
            }
            for (auto const [index, element] : view.enumerate()) {
                auto writer = run.get_mut(2 + index.raw()).expect("the window is inside the run");
                *writer = *element * (static_cast<int>(index.raw()) + 1);
            }
            return view.index(4).is_none() ? sum : -1;
        });
    });
    CRUCIBLE_TEST_ASSERT(kTest, total == 3 + 4 + 5 + 6);
    FixedArray<int, 6> const expected{1, 2, 3, 8, 15, 24};
    bool const is_equal =
        values.with_view([&expected](auto run) noexcept { return ::foundation::core::equal(run, expected.view()); });
    CRUCIBLE_TEST_ASSERT(kTest, is_equal);
}

void test_scope_of_an_empty_view() {
    View<int const> const empty{};
    std::size_t const turns = mint_branded_scope(empty, [](auto view) noexcept {
        std::size_t count = 0;
        for ([[maybe_unused]] auto const index : view.indices()) {
            ++count;
        }
        return view.index(0).is_none() && view.size() == 0 ? count : std::size_t{1};
    });
    CRUCIBLE_TEST_ASSERT(kTest, turns == 0);
}

// A scope takes a View of more than 0xFFFFFFFF elements, and its index holds
// a position past 32 bits.  The View is a foreign View over one element with
// a larger count, and the body reads no element, so no read leaves the
// element.  The index of the last position keeps each bit of its position.
void test_scope_past_32_bits() {
    constexpr std::size_t wide_count = std::size_t{0xFFFFFFFFu} + 2;
    FixedArray<float, 1> const storage{1.0f};
    View<float const> const wide = ::foundation::core::mint_foreign_view(&*storage.get(0).expect("one element"),
                                                                         ::foundation::core::ElementCount{wide_count});
    std::size_t const last = mint_branded_scope(wide, [](auto view) noexcept {
        return view.index(wide_count - 1).expect("the last position is below the count").raw();
    });
    CRUCIBLE_TEST_ASSERT(kTest, last == wide_count - 1);
}

// A parallel array of the same count takes the brand of the scope, so one
// index reads each array.  A parallel array of a different count gives no
// value, and two empty arrays have the same count.
void test_parallel_view_shares_the_index() {
    FixedArray<int, 4> keys{1, 2, 3, 4};
    auto values = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::uint64_t, 4>,
                                                 ::foundation::core::FixedArray<std::uint64_t, 4>{10, 20, 30, 40});
    FixedArray<std::uint64_t, 3> short_values{7, 8, 9};
    std::uint64_t const total = values.with_mut([&keys, &short_values](auto run) noexcept {
        View<std::uint64_t const, 4> const column_run = run.view();
        return mint_branded_scope(keys.view(), [column_run, &run, &short_values](auto view) noexcept {
            if (view.parallel(short_values.view()).is_some()) {
                return std::uint64_t{0};
            }
            auto const column = view.parallel(column_run).expect("the two arrays have the same count");
            std::uint64_t sum = 0;
            for (auto const index : view.indices()) {
                sum += static_cast<std::uint64_t>(view.at(index)) * column.at(index);
                auto writer = run.get_mut(index.raw()).expect("the two arrays have the same count");
                *writer += 1;
            }
            return sum;
        });
    });
    CRUCIBLE_TEST_ASSERT(kTest, total == 1 * 10 + 2 * 20 + 3 * 30 + 4 * 40);
    FixedArray<std::uint64_t, 4> const expected{11, 21, 31, 41};
    bool const is_equal =
        values.with_view([&expected](auto run) noexcept { return ::foundation::core::equal(run, expected.view()); });
    CRUCIBLE_TEST_ASSERT(kTest, is_equal);

    View<int const> const empty{};
    bool const is_parallel = mint_branded_scope(empty, [](auto view) noexcept {
        View<std::uint64_t const> const other_empty{};
        return view.parallel(other_empty).is_some();
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_parallel);
}

// The property: for random runs and random windows, each index of the scope
// reads the element of the model at the same position.
void test_scope_agrees_with_the_index_model(PropertyPlan const& plan) {
    property(kTest, plan, "a branded scope agrees with the index model", RunCount{512}, [](Draw& draw) noexcept {
        Run run{};
        for (auto const index : run.indices()) {
            run.set(index, draw.word());
        }
        std::size_t const offset = draw.integer<std::size_t>(0, run_size);
        std::size_t const size = draw.integer<std::size_t>(0, run_size - offset);
        View<std::uint64_t const> const window = run.view().window(offset, size).expect("the window fits");
        return mint_branded_scope(window, [&run, offset, size](auto view) noexcept {
            bool equal = view.size() == size;
            std::size_t position = 0;
            for (auto const [index, element] : view.enumerate()) {
                equal = equal && index.raw() == position && *element == element_at(run, offset + position);
                equal = equal && view.at(index) == *element;
                ++position;
            }
            return equal && position == size && view.index(size).is_none();
        });
    });
}

// The property: for random runs of a HeapArray, a scope over its ViewMut writes
// each element at the position of its index, and it writes no other element.  A
// read run of the same count takes the brand, and a run of a different count
// gives no value.
void test_writes_agree_with_the_index_model(PropertyPlan const& plan) {
    property(kTest, plan, "the writer of a branded scope agrees with the index model", RunCount{512},
             [](Draw& draw) noexcept {
                 Run model{};
                 Run added{};
                 for (auto const index : model.indices()) {
                     model.set(index, draw.word());
                     added.set(index, draw.word());
                 }
                 std::size_t const size = draw.integer<std::size_t>(0, run_size);
                 std::size_t const skipped = draw.integer<std::size_t>(0, run_size);
                 View<std::uint64_t const> const steps = added.view().window(0, size).expect("the prefix fits");
                 auto written = ::foundation::core::mint_heap_array_copy<std::uint64_t>(
                     allocation(), model.view().window(0, size).expect("the prefix fits"));
                 auto [count, held] = ::foundation::core::with_mut(std::move(written), [&](auto run) noexcept {
                     return mint_branded_scope(std::move(run), [&](auto& writer) noexcept {
                         auto const own = writer.view();
                         auto const other = own.parallel(steps).expect("the two runs have one count");
                         std::size_t turns = 0;
                         for (auto const index : writer.indices()) {
                             if (index.raw() != skipped) writer.set(index, own.at(index) + other.at(index));
                             ++turns;
                         }
                         bool const is_apart = own.parallel(added.view()).is_some() == (size == run_size);
                         return is_apart ? turns : run_size + 1;
                     });
                 });
                 bool equal = count == size && held.size() == size;
                 std::size_t position = 0;
                 for (std::uint64_t const& element : held.view()) {
                     std::uint64_t const step = position == skipped ? 0 : element_at(added, position);
                     equal = equal && element == element_at(model, position) + step;
                     ++position;
                 }
                 return equal && position == size;
             });
}

// take_next of a kept cursor of indices() and of enumerate() gives each index
// and each pair one time, in order, and no value at the end, also for a second
// call.  The Ref of a pair reads a const element of the run.
void test_take_next_of_a_scope() {
    FixedArray<int, 4> values{5, 6, 7, 8};
    bool const is_each = mint_branded_scope(values.view(), [](auto view) noexcept {
        auto indexes = view.indices().begin();
        auto pairs = view.enumerate().begin();
        bool is_equal = true;
        for (std::size_t position = 0; position < 4; ++position) {
            bool const is_index = take_next(indexes).match(
                [position](auto index) noexcept { return index.raw() == position; }, [] noexcept { return false; });
            bool const is_pair = take_next(pairs).match(
                [position](auto pair) noexcept {
                    auto const [index, element] = pair;
                    static_assert(std::is_const_v<std::remove_reference_t<decltype(*element)>>);
                    return index.raw() == position && *element == static_cast<int>(position) + 5;
                },
                [] noexcept { return false; });
            is_equal = is_equal && is_index && is_pair;
        }
        bool const is_at_end = indexes == view.indices().end() && pairs == view.enumerate().end();
        bool const is_none = take_next(indexes).is_none() && take_next(pairs).is_none();
        return is_equal && is_at_end && is_none && take_next(indexes).is_none();
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_each);
}

// A cursor of a scope never leaves its loop: a read at the end and a step
// past the end end the process in each build.  The End of a range gives no
// read, so each check takes a kept cursor that its steps took to the end.
// Each one runs in a child through expect_dies of the Check family.
void test_cursors_at_the_end_abort(::fixy::TestRunnerCtx const& test) {
    FixedArray<int, 3> values{1, 2, 3};
    std::size_t const count = mint_branded_scope(values.view(), [&test](auto view) noexcept {
        ::fixy::check::expect_dies(
            test,
            [&view] noexcept {
                auto cursor = view.indices().begin();
                ++cursor;
                ++cursor;
                ++cursor;
                static_cast<void>(*cursor);
            },
            ::fixy::TextView{
                "foundation: fatal: a read through the end cursor of a loop over the indexes of a branded view"});
        ::fixy::check::expect_dies(
            test,
            [&view] noexcept {
                auto cursor = view.indices().begin();
                for (int step = 0; step < 4; ++step) {
                    ++cursor;
                }
            },
            ::fixy::TextView{
                "foundation: fatal: a step past the end cursor of a loop over the indexes of a branded view"});
        ::fixy::check::expect_dies(
            test,
            [&view] noexcept {
                auto cursor = view.enumerate().begin();
                ++cursor;
                ++cursor;
                ++cursor;
                static_cast<void>(*cursor);
            },
            ::fixy::TextView{
                "foundation: fatal: a read through the end cursor of an enumerate loop over a branded view"});
        ::fixy::check::expect_dies(
            test,
            [&view] noexcept {
                auto cursor = view.enumerate().begin();
                for (int step = 0; step < 4; ++step) {
                    ++cursor;
                }
            },
            ::fixy::TextView{"foundation: fatal: a step past the end cursor of an enumerate loop over a branded view"});
        return view.size();
    });
    CRUCIBLE_TEST_ASSERT(kTest, count == 3);
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    test_scope_reads_each_element();
    test_scope_of_an_empty_view();
    test_scope_past_32_bits();
    test_parallel_view_shares_the_index();
    test_scope_agrees_with_the_index_model(plan);
    test_writes_agree_with_the_index_model(plan);
    test_take_next_of_a_scope();
    test_cursors_at_the_end_abort(test);
    ::fixy::check::pass(kTest, "test_core_branded: all tests passed\n");
    return 0;
}
