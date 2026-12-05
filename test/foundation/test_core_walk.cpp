// Tests of the Walk family of foundation/core/Walk.h: the adapters and the
// terminals of a walk over a View.  Each property compares a chain with a
// loop over the proven indexes of the same array, which is the model.  The
// properties run on fixy/check/Property.h, which shrinks a failure to a small
// input.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/effects/Effect.h>

#include "property_main.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::ElementCount;
using ::foundation::core::FixedArray;
using ::foundation::core::Index;
using ::foundation::core::LengthMismatch;
using ::foundation::core::View;

constexpr std::size_t run_size = 64;

using Run = FixedArray<std::uint64_t, run_size>;

// The element at a position below the size of the run.
[[nodiscard]] std::uint64_t element_at(Run const& run, std::size_t position) {
    return run.at(Index<run_size>::check(position).expect("the position is below the size of the run"));
}

// The run of drawn values below 1000.
[[nodiscard]] Run draw_run(Draw& draw) noexcept {
    Run run{};
    for (auto const index : run.indices()) {
        std::uint64_t const value = draw.integer<std::uint64_t>(0, 999);
        run.set(index, value);
    }
    return run;
}

[[nodiscard]] constexpr bool is_kept(std::uint64_t const& value) noexcept { return value % 3 != 0; }

// A float fold adds in the left order, so the bits are the bits of the plain
// loop.  The order (1e8 + 1) - 1e8 + 1 gives 1, and a different order gives 2.
void test_float_fold_runs_left_to_right() {
    FixedArray<float, 4> const values{1.0e8f, 1.0f, -1.0e8f, 1.0f};
    float const folded =
        values.view().walk().fold(0.0f, [](float sum, float const& value) noexcept { return sum + value; });
    float plain = 0.0f;
    for (float const value : values) {
        plain += value;
    }
    using ::foundation::core::bit_cast;
    CRUCIBLE_TEST_ASSERT(kTest, bit_cast<std::uint32_t>(folded) == bit_cast<std::uint32_t>(plain));
    CRUCIBLE_TEST_ASSERT(kTest, bit_cast<std::uint32_t>(folded) == bit_cast<std::uint32_t>(1.0f));
}

// The writer of a frame writes the elements that the walks of the View then
// read.  get_mut writes each element of a window, and write_each writes each
// element from the element of a source at the same position.
void test_writer_writes_what_the_walk_reads() {
    auto values = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 5>,
                                                 FixedArray<int, 5>{1, 2, 3, 4, 5});
    values.with_mut([](auto run) noexcept {
        auto middle = ::foundation::core::take_window(std::move(run), 1, 3).expect("three elements fit");
        for (std::size_t position = 0; position < middle.size(); ++position) {
            auto value = middle.get_mut(position).expect("the position is inside the window");
            *value *= 10;
        }
    });
    FixedArray<int, 5> const expected{1, 20, 30, 40, 5};
    bool const is_equal =
        values.with_view([&expected](auto run) noexcept { return ::foundation::core::equal(run, expected.view()); });
    CRUCIBLE_TEST_ASSERT(kTest, is_equal);
    int const middle_sum = values.with_view([](auto run) noexcept {
        return run.walk().skip(ElementCount{1}).limit(ElementCount{3}).fold(0, [](int sum, int const& value) noexcept {
            return sum + value;
        });
    });
    CRUCIBLE_TEST_ASSERT(kTest, middle_sum == 90);
    FixedArray<int, 3> const source{7, 8, 9};
    auto const [is_written, target] = ::foundation::core::build_fixed_array<int, 3>([&source](auto run) noexcept {
        return ::foundation::core::write_each(
                   std::move(run), [](int const origin) noexcept { return origin + 1; }, source.view())
            .is_ok();
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_written);
    CRUCIBLE_TEST_ASSERT(kTest, target == (FixedArray<int, 3>{8, 9, 10}));
}

void test_try_zip_compares_the_counts() {
    FixedArray<int, 6> const values{1, 2, 3, 4, 5, 6};
    View<int const> const head = values.view().window(0, 3).expect("three elements fit");
    View<int const> const tail = values.view().window(3, 3).expect("three elements fit");
    View<int const> const longer = values.view().window(1, 4).expect("four elements fit");
    CRUCIBLE_TEST_ASSERT(kTest, head.walk().try_zip(longer.walk()).is_err());
    bool const is_mismatch =
        head.walk()
            .try_zip(longer.walk())
            .match([](auto) noexcept { return false; }, [](LengthMismatch) noexcept { return true; });
    CRUCIBLE_TEST_ASSERT(kTest, is_mismatch);
    auto const pairs = head.walk().try_zip(tail.walk()).expect("the two windows hold three elements");
    CRUCIBLE_TEST_ASSERT(kTest, pairs.size() == 3);
    int total = 0;
    for (auto const [first, second] : pairs) {
        CRUCIBLE_TEST_ASSERT(kTest, *second == *first + 3);
        total += *first;
    }
    CRUCIBLE_TEST_ASSERT(kTest, total == 1 + 2 + 3);
    View<int const> const empty{};
    CRUCIBLE_TEST_ASSERT(kTest,
                         empty.walk().try_zip(empty.walk()).expect("two empty runs hold zero elements").size() == 0);
}

// The property: for random runs and counts, each chain gives the value of the
// loop over the indexes of the model.  A run draws its values first, so a
// failure shrinks to a short window of small values.
void test_chains_agree_with_the_index_model(PropertyPlan const& plan) {
    property(kTest, plan, "each chain of a walk agrees with the index model", RunCount{1024}, [](Draw& draw) noexcept {
        Run const run = draw_run(draw);
        Run const other = draw_run(draw);
        std::size_t const size = draw.integer<std::size_t>(0, run_size);
        std::size_t const limit = draw.integer<std::size_t>(0, run_size + 1);
        std::size_t const skipped = draw.integer<std::size_t>(0, run_size + 1);
        std::uint64_t const wanted = draw.integer<std::uint64_t>(0, 999);
        View<std::uint64_t const> const elements = run.view().window(0, size).expect("the size is at most the run");
        View<std::uint64_t const> const others = other.view().window(0, size).expect("the size is at most the run");

        std::uint64_t model_squares = 0;
        std::size_t model_kept = 0;
        std::uint64_t model_kept_prefix = 0;
        std::size_t kept_so_far = 0;
        std::uint64_t model_skipped = 0;
        std::uint64_t model_dot = 0;
        bool is_wanted_found = false;
        bool is_each_below = true;
        for (std::size_t position = 0; position < size; ++position) {
            std::uint64_t const value = element_at(run, position);
            model_squares = model_squares * 31 + value * value;
            if (is_kept(value)) {
                ++model_kept;
                if (kept_so_far < limit) {
                    model_kept_prefix = model_kept_prefix * 7 + value;
                    ++kept_so_far;
                }
            }
            if (position >= skipped) model_skipped += value;
            model_dot += value * element_at(other, position);
            is_wanted_found = is_wanted_found || value == wanted;
            is_each_below = is_each_below && value < wanted;
        }

        std::uint64_t const squares = elements.walk()
                                          .map([](std::uint64_t const& value) noexcept { return value * value; })
                                          .fold(std::uint64_t{0}, [](std::uint64_t acc, std::uint64_t square) noexcept {
                                              return acc * 31 + square;
                                          });
        std::uint64_t const kept_prefix =
            elements.walk()
                .filter(is_kept)
                .limit(ElementCount{limit})
                .fold(std::uint64_t{0},
                      [](std::uint64_t acc, std::uint64_t const& value) noexcept { return acc * 7 + value; });
        std::uint64_t const skipped_sum =
            elements.walk()
                .skip(ElementCount{skipped})
                .fold(std::uint64_t{0},
                      [](std::uint64_t acc, std::uint64_t const& value) noexcept { return acc + value; });
        std::uint64_t const dot = elements.walk()
                                      .try_zip(others.walk())
                                      .expect("the two windows hold size elements")
                                      .map([](auto const& pair) noexcept {
                                          auto const& [first, second] = pair;
                                          return *first * *second;
                                      })
                                      .fold(std::uint64_t{0}, [](std::uint64_t acc, std::uint64_t product) noexcept {
                                          return acc + product;
                                      });
        bool const is_wanted_any =
            elements.walk().any_of([wanted](std::uint64_t const& value) noexcept { return value == wanted; });
        bool const is_below_all =
            elements.walk().all_of([wanted](std::uint64_t const& value) noexcept { return value < wanted; });
        bool is_agreed = squares == model_squares && elements.walk().filter(is_kept).count() == model_kept
                      && kept_prefix == model_kept_prefix && skipped_sum == model_skipped
                      && elements.walk().limit(ElementCount{limit}).size() == (limit < size ? limit : size)
                      && dot == model_dot && is_wanted_any == is_wanted_found && is_below_all == is_each_below;

        std::size_t cursor_kept = 0;
        for (std::uint64_t const value : elements.walk().filter(is_kept)) {
            is_agreed = is_agreed && is_kept(value);
            ++cursor_kept;
        }
        is_agreed = is_agreed && cursor_kept == model_kept;

        // flat_map: each element gives the run of its first value % 8
        // elements of the other run.
        std::size_t model_flat = 0;
        for (std::size_t position = 0; position < size; ++position) {
            model_flat += element_at(run, position) % 8;
        }
        View<std::uint64_t const> const pool = other.view();
        std::size_t const flat = elements.walk()
                                     .flat_map([pool](std::uint64_t const& value) noexcept {
                                         return pool.window(0, value % 8).expect("a prefix fits").walk();
                                     })
                                     .count();
        return is_agreed && flat == model_flat;
    });
}

// The brand of the nodes of a chain of the tests.
struct ChainNodeBrand final {};

struct ChainNode;

// The Ref of a node of a chain of the tests, with the brand of the nodes.
using NodeRef = ::foundation::core::Ref<ChainNode const, ChainNodeBrand>;
using NodeLink = ::foundation::core::Option<NodeRef>;

// A node of a chain of the tests: a value and the link to the next node.
struct ChainNode {
    using brand_type = ChainNodeBrand;

    int value = 0;
    NodeLink next{::foundation::core::none};
};

// The step of a chain of the tests: the next node of a node.
struct NextChainNode {
    [[nodiscard]] constexpr NodeLink operator()(NodeRef const& node) const noexcept { return node->next; }
};

// The link to a node of a chain of the tests.
[[nodiscard]] NodeLink link_to(ChainNode const& node) noexcept { return NodeLink::some(::foundation::core::to(node)); }

// A walk of a chain gives each node from the first link to the first node
// with no next node, in the order of the links, and an empty first link gives
// no node.  The terminals stop where the walk of the chain stops.
void test_chain_walk_follows_each_link() {
    using ::foundation::core::walk_chain;
    ChainNode const fourth{.value = 4, .next = ::foundation::core::none};
    ChainNode const third{.value = 3, .next = link_to(fourth)};
    ChainNode const second{.value = 2, .next = link_to(third)};
    ChainNode const first{.value = 1, .next = link_to(second)};

    int const total = walk_chain(link_to(first), NextChainNode{}).fold(0, [](int sum, NodeRef node) noexcept {
        return sum * 10 + node->value;
    });
    CRUCIBLE_TEST_ASSERT(kTest, total == 1234);
    CRUCIBLE_TEST_ASSERT(kTest, walk_chain(link_to(first), NextChainNode{}).count() == 4);
    CRUCIBLE_TEST_ASSERT(kTest, walk_chain(link_to(third), NextChainNode{}).count() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, walk_chain(NodeLink{::foundation::core::none}, NextChainNode{}).count() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, walk_chain(link_to(first), NextChainNode{}).any_of([](NodeRef const& node) noexcept {
        return node->value == 3;
    }));
    CRUCIBLE_TEST_ASSERT(kTest, !walk_chain(link_to(first), NextChainNode{}).any_of([](NodeRef const& node) noexcept {
        return node->value == 5;
    }));
    CRUCIBLE_TEST_ASSERT(kTest, walk_chain(link_to(first), NextChainNode{}).all_of([](NodeRef const& node) noexcept {
        return node->value > 0;
    }));

    // The cursor loop reads the same nodes, and a break leaves the chain.
    auto const chain = walk_chain(link_to(first), NextChainNode{});
    int read = 0;
    for (NodeRef const node : chain) {
        if (node->value == 3) break;
        read = read * 10 + node->value;
    }
    CRUCIBLE_TEST_ASSERT(kTest, read == 12);
    CRUCIBLE_TEST_ASSERT(kTest, chain.begin() == chain.begin() && !(chain.begin() == chain.end()));
    auto const empty = walk_chain(NodeLink{::foundation::core::none}, NextChainNode{});
    CRUCIBLE_TEST_ASSERT(kTest, empty.begin() == empty.end());
}

// take_next of a kept cursor of a zip gives each pair one time, in order, and
// no value at the end, also for a second call.  A Ref part reads a const
// element, and a value part of a map stays a value.
void test_take_next_of_a_zip() {
    FixedArray<int, 4> const values{1, 2, 3, 4};
    auto const pairs =
        values.view().walk().zip(values.view().walk().map([](int const& value) noexcept { return value * 10; }));
    auto cursor = pairs.begin();
    int sum = 0;
    for (int position = 0; position < 4; ++position) {
        sum += take_next(cursor).match(
            [position](auto pair) noexcept {
                auto const [element, tenfold] = pair;
                bool const is_pair = *element == position + 1 && tenfold == (position + 1) * 10;
                return is_pair ? *element + tenfold : -1000;
            },
            [] noexcept { return -1000; });
    }
    CRUCIBLE_TEST_ASSERT(kTest, sum == 110);
    CRUCIBLE_TEST_ASSERT(kTest, cursor == pairs.end() && take_next(cursor).is_none() && take_next(cursor).is_none());
}

// A cursor of a walk never leaves its loop: a read at the end and a step
// past the end end the process in each build.  The end of a zip walk is the
// End of its loop, which gives no read, so the two checks of a zip take a
// kept cursor that its steps took to the end.  Each one runs in a child
// through expect_dies of the Check family.
void test_cursors_at_the_end_abort(::fixy::TestRunnerCtx const& test) {
    using ::fixy::check::expect_dies;
    FixedArray<int, 4> const values{1, 2, 3, 4};
    expect_dies(
        test,
        [&values] noexcept {
            auto const pairs = values.view().walk().zip(values.view().walk());
            auto cursor = pairs.begin();
            for (int step = 0; step < 4; ++step) {
                ++cursor;
            }
            static_cast<void>(*cursor);
        },
        ::fixy::TextView{"foundation: fatal: a read through the end cursor of a zip walk"});
    expect_dies(
        test,
        [&values] noexcept {
            auto const pairs = values.view().walk().zip(values.view().walk());
            auto cursor = pairs.begin();
            for (int step = 0; step < 5; ++step) {
                ++cursor;
            }
        },
        ::fixy::TextView{"foundation: fatal: a step past the end cursor of a zip walk"});
    expect_dies(
        test,
        [&values] noexcept {
            auto const kept =
                values.view().walk().filter([](int const&) noexcept { return true; }).limit(ElementCount{2});
            static_cast<void>(*kept.end());
        },
        ::fixy::TextView{"foundation: fatal: a read through the end cursor of a limit of a walk"});
    expect_dies(
        test,
        [&values] noexcept {
            auto const kept =
                values.view().walk().filter([](int const&) noexcept { return true; }).limit(ElementCount{2});
            auto cursor = kept.begin();
            ++cursor;
            ++cursor;
            ++cursor;
        },
        ::fixy::TextView{"foundation: fatal: a step past the end cursor of a limit of a walk"});
    expect_dies(
        test,
        [&values] noexcept {
            auto const doubled = values.view().walk().map([](int const& value) noexcept { return value * 2; });
            static_cast<void>(*doubled.end());
        },
        ::fixy::TextView{"foundation: fatal: a read through the end cursor of a View"});
    expect_dies(
        test,
        [] noexcept {
            auto const chain = ::foundation::core::walk_chain(NodeLink{::foundation::core::none}, NextChainNode{});
            static_cast<void>(*chain.end());
        },
        ::fixy::TextView{"foundation: fatal: a read through the end cursor of a chain walk"});
    expect_dies(
        test,
        [] noexcept {
            auto const chain = ::foundation::core::walk_chain(NodeLink{::foundation::core::none}, NextChainNode{});
            auto cursor = chain.end();
            ++cursor;
        },
        ::fixy::TextView{"foundation: fatal: a step past the end cursor of a chain walk"});
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    test_float_fold_runs_left_to_right();
    test_writer_writes_what_the_walk_reads();
    test_try_zip_compares_the_counts();
    test_chains_agree_with_the_index_model(plan);
    test_chain_walk_follows_each_link();
    test_take_next_of_a_zip();
    test_cursors_at_the_end_abort(test);
    ::fixy::check::pass(kTest, "test_core_walk: all tests passed\n");
    return 0;
}
