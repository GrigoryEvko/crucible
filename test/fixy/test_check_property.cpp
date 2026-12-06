// The property tests of fixy/check/Property.h.
//
// A property that holds passes each run.  The draws of one name and plan are
// the same in each replay, and a second name or seed gives a second stream.
// The scale of the plan multiplies each count, and the plan refuses each
// argument that is no flag.  Each draw stays in its range: the magnitude
// draw gives small and large values of each sign in its first runs, the
// float draw gives each of its 16 edge values in its first runs, the range
// draw gives the edges of its range, and the list, enumerator and one_of
// draws give each of their forms.  A property that fails ends the test with
// the shrunk input, and the shrunk input is the least input that fails: 1000
// for x < 1000, -101 for -100 <= x, 2^40 for a magnitude below 2^40, [3, 101]
// for a list that must not hold 3 and a value above 100, and [] 990 for a
// mark of 990 or more after a list of elements of three words.  A run of more
// words than the record replays as it ran.
// An oracle compares popcount of the Scalar family with a model that counts
// the bits one at a time.  Each failure runs inside expect_dies, which
// requires its report.  The edge values of the float draws are bit patterns
// that this file states, not values that the runner computes.

#include "property_main.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>

#include <cstddef>
#include <cstdint>

namespace {

using ::fixy::check::Draw;
using ::fixy::check::expect_dies;
using ::fixy::check::mint_property_plan;
using ::fixy::check::oracle;
using ::fixy::check::pass;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using Test = ::fixy::TestRunnerCtx;

// The plan with no flag: the seed 0 and the scale 1.  The tests of the exact
// draws, counts and shrunk inputs of the runner run under it, so their result
// stays the same under each plan of the search.
[[nodiscard]] PropertyPlan fixed_plan(Test const& test) noexcept {
    return mint_property_plan(test, ::fixy::View<::fixy::TextView const>{});
}

void holding_property(Test const& test, PropertyPlan const& plan) {
    property(test, plan, "twice an integer is even", RunCount{500}, [](Draw& draw) noexcept {
        std::int32_t const value = draw.integer<std::int32_t>(-1000, 1000);
        return value * 2 % 2 == 0;
    });
    pass(test, "  holding_property: PASSED\n");
}

// The sum of the first words of 50 runs of a property.
[[nodiscard]] std::uint64_t sum_of_words(Test const& test, PropertyPlan const& plan, ::fixy::TextView name) noexcept {
    std::uint64_t sum = 0;
    property(test, plan, name, RunCount{50}, [&sum](Draw& draw) noexcept {
        sum += draw.word();
        return true;
    });
    return sum;
}

// The draws of one name and plan are the same in each replay.  A second name
// or a second seed gives a second stream.
void draws_are_deterministic(Test const& test) {
    PropertyPlan const plan = fixed_plan(test);
    ::fixy::FixedArray<::fixy::TextView, 1> const seed_flags{::fixy::TextView{"--seed=0x5EED"}};
    PropertyPlan const seeded = mint_property_plan(test, seed_flags.view());
    std::uint64_t const first = sum_of_words(test, plan, "the sum of the words");
    std::uint64_t const second = sum_of_words(test, plan, "the sum of the words");
    std::uint64_t const renamed = sum_of_words(test, plan, "the sum of the words, renamed");
    std::uint64_t const reseeded = sum_of_words(test, seeded, "the sum of the words");
    CRUCIBLE_TEST_ASSERT(test, first == second && first != 0);
    CRUCIBLE_TEST_ASSERT(test, renamed != first && reseeded != first && renamed != reseeded);
    pass(test, "  draws_are_deterministic: PASSED\n");
}

// The first word of run 0 of the name "the first word".  A separate program
// computed the two values from the reference forms of SipHash-2-4 and of
// Philox4x32-10, by the rule of the key and the words of Property.h, and
// checked each form against its published vectors.  So the words are the
// same on each host and ISA level.
void first_word_has_the_stated_bits(Test const& test) {
    ::fixy::FixedArray<::fixy::TextView, 1> const seed_flags{::fixy::TextView{"--seed=0x5EED"}};
    PropertyPlan const seeded = mint_property_plan(test, seed_flags.view());
    std::uint64_t first = 0;
    std::uint64_t first_seeded = 0;
    property(test, fixed_plan(test), "the first word", RunCount{1}, [&first](Draw& draw) noexcept {
        first = draw.word();
        return true;
    });
    property(test, seeded, "the first word", RunCount{1}, [&first_seeded](Draw& draw) noexcept {
        first_seeded = draw.word();
        return true;
    });
    CRUCIBLE_TEST_ASSERT(test, first == 0x80E0077D4639E9C3u && first_seeded == 0xD8EB8839238AC84Du);
    pass(test, "  first_word_has_the_stated_bits: PASSED\n");
}

// The plan reads the two flags, in decimal or in hexadecimal digits.
void plan_reads_the_flags(Test const& test) {
    PropertyPlan const plan = fixed_plan(test);
    CRUCIBLE_TEST_ASSERT(test, plan.seed() == 0 && plan.scale() == 1);
    ::fixy::FixedArray<::fixy::TextView, 2> const hexadecimal{::fixy::TextView{"--seed=0x10"},
                                                              ::fixy::TextView{"--scale=2"}};
    PropertyPlan const read = mint_property_plan(test, hexadecimal.view());
    CRUCIBLE_TEST_ASSERT(test, read.seed() == 16 && read.scale() == 2);
    ::fixy::FixedArray<::fixy::TextView, 1> const decimal{::fixy::TextView{"--seed=12"}};
    PropertyPlan const decimal_plan = mint_property_plan(test, decimal.view());
    CRUCIBLE_TEST_ASSERT(test, decimal_plan.seed() == 12 && decimal_plan.scale() == 1);
    pass(test, "  plan_reads_the_flags: PASSED\n");
}

// The plan ends the process for each argument that is no flag, for a second
// copy of a flag, for a value that is no integer, and for the scale 0.
void plan_refuses_other_arguments(Test const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            ::fixy::FixedArray<::fixy::TextView, 1> const flags{::fixy::TextView{"--iters=5"}};
            static_cast<void>(mint_property_plan(test, flags.view()));
        },
        ::fixy::TextView{"property: the argument \"--iters=5\" is no flag of the plan."});
    expect_dies(
        test,
        [&test] noexcept {
            ::fixy::FixedArray<::fixy::TextView, 2> const flags{::fixy::TextView{"--seed=1"},
                                                                ::fixy::TextView{"--seed=2"}};
            static_cast<void>(mint_property_plan(test, flags.view()));
        },
        ::fixy::TextView{"property: the argument \"--seed=2\" is a second --seed=."});
    expect_dies(
        test,
        [&test] noexcept {
            ::fixy::FixedArray<::fixy::TextView, 1> const flags{::fixy::TextView{"--scale=0"}};
            static_cast<void>(mint_property_plan(test, flags.view()));
        },
        ::fixy::TextView{"property: the argument \"--scale=0\" gives the scale 0."});
    expect_dies(
        test,
        [&test] noexcept {
            ::fixy::FixedArray<::fixy::TextView, 1> const flags{::fixy::TextView{"--seed=0x1g"}};
            static_cast<void>(mint_property_plan(test, flags.view()));
        },
        ::fixy::TextView{"property: the value of the argument \"--seed=0x1g\" is no decimal or 0x hexadecimal"});
    pass(test, "  plan_refuses_other_arguments: PASSED\n");
}

// Each property runs its count times the scale of the plan.
void scale_multiplies_the_count(Test const& test) {
    ::fixy::FixedArray<::fixy::TextView, 1> const flags{::fixy::TextView{"--scale=3"}};
    PropertyPlan const plan = mint_property_plan(test, flags.view());
    std::uint64_t calls = 0;
    property(test, plan, "a count of the runs", RunCount{7}, [&calls](Draw&) noexcept {
        ++calls;
        return true;
    });
    CRUCIBLE_TEST_ASSERT(test, calls == 21);
    pass(test, "  scale_multiplies_the_count: PASSED\n");
}

// Each value of a draw is in its range, also at the limits of the type.
void draws_stay_in_range(Test const& test) {
    std::uint32_t negative_count = 0;
    std::uint32_t true_count = 0;
    property(test, fixed_plan(test), "each draw stays in its range", RunCount{2000},
             [&negative_count, &true_count](Draw& draw) noexcept {
                 std::int64_t const wide =
                     draw.integer<std::int64_t>(::fixy::min_of<std::int64_t>, ::fixy::max_of<std::int64_t>);
                 std::uint8_t const byte = draw.integer<std::uint8_t>(3, 7);
                 std::int16_t const negative = draw.integer<std::int16_t>(-300, -200);
                 std::uint64_t const top =
                     draw.integer<std::uint64_t>(::fixy::max_of<std::uint64_t> - 2, ::fixy::max_of<std::uint64_t>);
                 negative_count += wide < 0 ? 1U : 0U;
                 true_count += draw.boolean() ? 1U : 0U;
                 return byte >= 3 && byte <= 7 && negative >= -300 && negative <= -200
                     && top >= ::fixy::max_of<std::uint64_t> - 2;
             });
    // Each side of a range and each bool comes up in about half of the runs.
    CRUCIBLE_TEST_ASSERT(test, negative_count > 800 && negative_count < 1200);
    CRUCIBLE_TEST_ASSERT(test, true_count > 800 && true_count < 1200);
    pass(test, "  draws_stay_in_range: PASSED\n");
}

// The sizes of the values of the magnitude draw: one count for each kind.
struct MagnitudeTally {
    std::uint32_t small_word = 0;
    std::uint32_t large_word = 0;
    std::uint32_t small_positive = 0;
    std::uint32_t small_negative = 0;
    std::uint32_t large_positive = 0;
    std::uint32_t large_negative = 0;
    std::uint32_t negative_byte = 0;
    std::uint32_t positive_byte = 0;
};

// The magnitude draw gives a value below 2^8 and a value above 2^56 in its
// first 256 runs, each with each sign for a signed type, and both signs for
// a type of 8 bits.
void magnitude_draw_gives_each_size(Test const& test) {
    constexpr std::uint64_t small_bound = std::uint64_t{1} << 8;
    constexpr std::uint64_t large_bound = std::uint64_t{1} << 56;
    constexpr std::int64_t small_signed = std::int64_t{1} << 8;
    constexpr std::int64_t large_signed = std::int64_t{1} << 56;
    MagnitudeTally tally{};
    property(test, fixed_plan(test), "the magnitude draw gives each size", RunCount{256},
             [&tally](Draw& draw) noexcept {
                 std::uint64_t const word = draw.magnitude<std::uint64_t>();
                 std::int64_t const value = draw.magnitude<std::int64_t>();
                 std::int8_t const byte = draw.magnitude<std::int8_t>();
                 tally.small_word += word < small_bound ? 1U : 0U;
                 tally.large_word += word > large_bound ? 1U : 0U;
                 tally.small_positive += value > 0 && value < small_signed ? 1U : 0U;
                 tally.small_negative += value < 0 && value > -small_signed ? 1U : 0U;
                 tally.large_positive += value > large_signed ? 1U : 0U;
                 tally.large_negative += value < -large_signed ? 1U : 0U;
                 tally.negative_byte += byte < 0 ? 1U : 0U;
                 tally.positive_byte += byte > 0 ? 1U : 0U;
                 return true;
             });
    CRUCIBLE_TEST_ASSERT(test, tally.small_word > 0 && tally.large_word > 0);
    CRUCIBLE_TEST_ASSERT(test, tally.small_positive > 0 && tally.small_negative > 0);
    CRUCIBLE_TEST_ASSERT(test, tally.large_positive > 0 && tally.large_negative > 0);
    CRUCIBLE_TEST_ASSERT(test, tally.negative_byte > 0 && tally.positive_byte > 0);
    pass(test, "  magnitude_draw_gives_each_size: PASSED\n");
}

// A word of at least 2^40 fails, and the shrink gives exactly 2^40: the
// hidden count of bits shrinks to 41, and then the value to the least one
// that fails.  A signed value below -2^40 shrinks to -(2^40 + 1).
void magnitude_shrinks_to_the_least_value(Test const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "a word of each magnitude below 2^40", RunCount{500},
                     [](Draw& draw) noexcept { return draw.magnitude<std::uint64_t>() < (std::uint64_t{1} << 40); });
        },
        ::fixy::TextView{"property: the shrunk input: 1099511627776\n"});
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "a value of each magnitude of -2^40 or more", RunCount{500},
                     [](Draw& draw) noexcept { return draw.magnitude<std::int64_t>() >= -(std::int64_t{1} << 40); });
        },
        ::fixy::TextView{"property: the shrunk input: -1099511627777\n"});
    pass(test, "  magnitude_shrinks_to_the_least_value: PASSED\n");
}

// The 16 edge values of the float draw, in the order of Draw::floating:
// +0, -0, +1, -1, the smallest subnormal, the largest subnormal, the smallest
// normal and the largest finite value with each sign, +inf, -inf, the quiet
// NaN, and the signaling NaN with the sign bit and the payload 1.
constexpr ::fixy::FixedArray<std::uint32_t, 16> kFloatEdges{
    0x00000000u, 0x80000000u, 0x3F800000u, 0xBF800000u, 0x00000001u, 0x80000001u, 0x007FFFFFu, 0x807FFFFFu,
    0x00800000u, 0x80800000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0xFF800001u,
};
constexpr ::fixy::FixedArray<std::uint64_t, 16> kDoubleEdges{
    0x0000000000000000u, 0x8000000000000000u, 0x3FF0000000000000u, 0xBFF0000000000000u,
    0x0000000000000001u, 0x8000000000000001u, 0x000FFFFFFFFFFFFFu, 0x800FFFFFFFFFFFFFu,
    0x0010000000000000u, 0x8010000000000000u, 0x7FEFFFFFFFFFFFFFu, 0xFFEFFFFFFFFFFFFFu,
    0x7FF0000000000000u, 0xFFF0000000000000u, 0x7FF8000000000000u, 0xFFF0000000000001u,
};

// The edge values that a draw gave, one bit for each, and the count of the
// values that are no edge value.
struct EdgeTally {
    std::uint32_t seen = 0;
    std::uint32_t general = 0;
};

// Marks the edge value that equals the bits, or counts a general value.
template <class Word, std::size_t Count>
void mark_edge(::fixy::FixedArray<Word, Count> const& edges, Word bits, EdgeTally& tally) noexcept {
    bool is_edge = false;
    std::uint32_t mask = 1;
    for (Word const edge : edges) {
        if (bits == edge) {
            tally.seen |= mask;
            is_edge = true;
        }
        mask <<= 1;
    }
    tally.general += is_edge ? 0U : 1U;
}

// The float and the double draw give each of their 16 edge values in their
// first 512 runs, and give general values too.
void float_draw_gives_each_edge(Test const& test) {
    EdgeTally floats{};
    EdgeTally doubles{};
    property(test, fixed_plan(test), "the edge values of the float draws", RunCount{512},
             [&floats, &doubles](Draw& draw) noexcept {
                 mark_edge(kFloatEdges, ::fixy::bit_cast<std::uint32_t>(draw.floating<float>()), floats);
                 mark_edge(kDoubleEdges, ::fixy::bit_cast<std::uint64_t>(draw.floating<double>()), doubles);
                 return true;
             });
    CRUCIBLE_TEST_ASSERT(test, floats.seen == 0xFFFFu && doubles.seen == 0xFFFFu);
    CRUCIBLE_TEST_ASSERT(test, floats.general > 150 && doubles.general > 150);
    pass(test, "  float_draw_gives_each_edge: PASSED\n");
}

// Each value of a range draw is in its range, and the edges of the range
// come up: the two bounds, the two zeros, the smallest subnormal with each
// sign, and 1 and -1.  A range above zero has its low bound as its origin.
void float_range_stays_inside(Test const& test) {
    ::fixy::Bounds<double> const wide = ::fixy::Bounds<double>::of(-2.5, 1e10).expect("-2.5 is below 1e10");
    ::fixy::Bounds<double> const above = ::fixy::Bounds<double>::of(1.5, 2.5).expect("1.5 is below 2.5");
    constexpr ::fixy::FixedArray<std::uint64_t, 8> wide_edges{
        0xC004000000000000u,  // -2.5
        0x4202A05F20000000u,  // 1e10
        0x0000000000000000u, 0x8000000000000000u, 0x0000000000000001u,
        0x8000000000000001u, 0x3FF0000000000000u, 0xBFF0000000000000u,
    };
    EdgeTally wide_tally{};
    EdgeTally above_tally{};
    constexpr ::fixy::FixedArray<std::uint64_t, 2> above_bounds{
        0x3FF8000000000000u,  // 1.5
        0x4004000000000000u,  // 2.5
    };
    property(test, fixed_plan(test), "the float range draw stays in its range", RunCount{1000},
             [&wide, &above, &wide_edges, &above_bounds, &wide_tally, &above_tally](Draw& draw) noexcept {
                 double const value = draw.floating(wide);
                 double const small = draw.floating(above);
                 mark_edge(wide_edges, ::fixy::bit_cast<std::uint64_t>(value), wide_tally);
                 mark_edge(above_bounds, ::fixy::bit_cast<std::uint64_t>(small), above_tally);
                 return value >= -2.5 && value <= 1e10 && small >= 1.5 && small <= 2.5;
             });
    CRUCIBLE_TEST_ASSERT(test, wide_tally.seen == 0xFFu && wide_tally.general > 300);
    CRUCIBLE_TEST_ASSERT(test, above_tally.seen == 0x3u);
    pass(test, "  float_range_stays_inside: PASSED\n");
}

enum class Sparse : std::uint8_t {
    first = 1,
    second = 5,
    third = 200
};

// The enumerator draw gives each enumerator of an enumeration with holes in
// its values, and no other value.  The one_of draw gives each of its arms.
void enumerator_and_one_of_draws(Test const& test) {
    ::fixy::FixedArray<std::uint32_t, 3> counts{};
    std::uint32_t integer_arms = 0;
    std::uint32_t bool_arms = 0;
    property(test, fixed_plan(test), "the enumerator and one_of draws", RunCount{300},
             [&counts, &integer_arms, &bool_arms](Draw& draw) noexcept {
                 Sparse const value = draw.enumerator<Sparse>();
                 auto const one = draw.one_of([](Draw& inner) noexcept { return inner.integer<std::int32_t>(-5, 5); },
                                              [](Draw& inner) noexcept { return inner.boolean(); });
                 integer_arms += one.is<std::int32_t>() ? 1U : 0U;
                 bool_arms += one.is<bool>() ? 1U : 0U;
                 switch (value) {
                     case Sparse::first:
                         counts.set(::fixy::index<0>(), counts.at(::fixy::index<0>()) + 1);
                         return true;
                     case Sparse::second:
                         counts.set(::fixy::index<1>(), counts.at(::fixy::index<1>()) + 1);
                         return true;
                     case Sparse::third:
                         counts.set(::fixy::index<2>(), counts.at(::fixy::index<2>()) + 1);
                         return true;
                     default:
                         return false;
                 }
             });
    CRUCIBLE_TEST_ASSERT(test, counts.at(::fixy::index<0>()) > 50 && counts.at(::fixy::index<1>()) > 50
                                   && counts.at(::fixy::index<2>()) > 50);
    CRUCIBLE_TEST_ASSERT(test, integer_arms > 100 && bool_arms > 100);
    pass(test, "  enumerator_and_one_of_draws: PASSED\n");
}

void failing_property_shrinks(Test const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "a value below 1000", RunCount{500},
                     [](Draw& draw) noexcept { return draw.integer<std::int64_t>(-1000000, 1000000) < 1000; });
        },
        ::fixy::TextView{"property: the shrunk input: 1000\n"});
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "a value of -100 or more", RunCount{500},
                     [](Draw& draw) noexcept { return draw.integer<std::int32_t>(-100000, -10) >= -100; });
        },
        ::fixy::TextView{"property: the shrunk input: -101\n"});
    pass(test, "  failing_property_shrinks: PASSED\n");
}

// A list that holds 3 and a value above 100 fails, and the shrink gives the
// least such list: the fewest elements, then the least values in order.
void list_shrinks_to_its_least_form(Test const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "no list holds 3 and a value above 100", RunCount{5000},
                     [](Draw& draw) noexcept {
                         auto const values =
                             draw.list<16>([](Draw& inner) noexcept { return inner.integer<std::uint32_t>(0, 1000); });
                         bool has_three = false;
                         bool has_large = false;
                         for (std::uint32_t const value : values) {
                             has_three = has_three || value == 3;
                             has_large = has_large || value > 100;
                         }
                         return !(has_three && has_large);
                     });
        },
        ::fixy::TextView{"property: the shrunk input: [3, 101]\n"});
    pass(test, "  list_shrinks_to_its_least_form: PASSED\n");
}

// An element of three words: a magnitude, which takes two words, and an
// integer of one word.
struct WidePair {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};

// A list of elements of three words, and a mark after it.  The shrink
// removes each element that the failure does not need with its words, and
// lowers the length of the list in the same edit, so the mark keeps its word.
// A failure that needs one element whose first value is above 100 and a mark
// above 500 keeps that element.  A failure that needs only a mark of 990 or
// more keeps no element: a removal of the element words alone, or a lower of
// the length alone, gives the mark a word of an element.
void list_of_wide_elements_shrinks_to_its_needed_elements(Test const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "no list of wide pairs holds a large first value under a large mark",
                     RunCount{5000}, [](Draw& draw) noexcept {
                         auto const pairs = draw.list<16>([](Draw& inner) noexcept {
                             std::uint32_t const first = inner.magnitude<std::uint32_t>();
                             std::uint32_t const second = inner.integer<std::uint32_t>(0, 1000);
                             return WidePair{.first = first, .second = second};
                         });
                         std::uint32_t const mark = draw.integer<std::uint32_t>(0, 1000);
                         bool has_large = false;
                         for (WidePair const pair : pairs) {
                             has_large = has_large || pair.first > 100;
                         }
                         return !(has_large && mark > 500);
                     });
        },
        ::fixy::TextView{"property: the shrunk input: [101, 0] 501\n"});
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "no mark after a list of wide pairs is 990 or more", RunCount{5000},
                     [](Draw& draw) noexcept {
                         auto const pairs = draw.list<16>([](Draw& inner) noexcept {
                             std::uint32_t const first = inner.magnitude<std::uint32_t>();
                             std::uint32_t const second = inner.integer<std::uint32_t>(0, 1000);
                             return WidePair{.first = first, .second = second};
                         });
                         std::uint32_t const mark = draw.integer<std::uint32_t>(0, 1000);
                         return pairs.size() > 16 || mark < 990;
                     });
        },
        ::fixy::TextView{"property: the shrunk input: [] 990\n"});
    pass(test, "  list_of_wide_elements_shrinks_to_its_needed_elements: PASSED\n");
}

// A float fails inside (1000, 2000), where no edge value of the range is, so
// the shrink gives the least double above 1000.  An enumerator shrinks to
// the least that fails, and so does the arm of a one_of.
void other_draws_shrink(Test const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "no double in (1000, 2000)", RunCount{5000}, [](Draw& draw) noexcept {
                double const value = draw.floating(::fixy::Bounds<double>::of(-1e6, 1e6).expect("-1e6 is below 1e6"));
                return !(value > 1000.0 && value < 2000.0);
            });
        },
        ::fixy::TextView{"property: the shrunk input: 1000.0000000000001\n"});
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "no third enumerator", RunCount{500},
                     [](Draw& draw) noexcept { return draw.enumerator<Sparse>() != Sparse::third; });
        },
        ::fixy::TextView{"property: the shrunk input: third\n"});
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "no arm holds true", RunCount{500}, [](Draw& draw) noexcept {
                auto const one = draw.one_of([](Draw& inner) noexcept { return inner.integer<std::int32_t>(-5, 5); },
                                             [](Draw& inner) noexcept { return inner.boolean(); });
                return one.match([](std::int32_t) noexcept { return true; },
                                 [](bool value) noexcept { return !value; });
            });
        },
        ::fixy::TextView{"property: the shrunk input: <1> true\n"});
    pass(test, "  other_draws_shrink: PASSED\n");
}

// The last of the bits of a run decides the failure.
[[nodiscard]] bool last_bit_is_zero(Draw& draw, std::size_t count) noexcept {
    std::uint8_t last = 0;
    for (std::size_t index = 0; index < count; ++index) {
        last = draw.integer<std::uint8_t>(0, 1);
    }
    return last == 0;
}

// A run of 300 words fails on its last word.  The record holds each word, so
// the shrink and the report replay the failed run: each other bit shrinks to
// 0, and the last stays 1.
void long_failure_replays(Test const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "the last of 300 bits is 0", RunCount{500},
                     [](Draw& draw) noexcept { return last_bit_is_zero(draw, 300); });
        },
        ::fixy::TextView{" 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1\n"});
    pass(test, "  long_failure_replays: PASSED\n");
}

// A run of 4200 words passes the cap of the record.  Each replay takes the
// words past the cap from Philox, so the last bit stays 1, and the lower
// pass sets each recorded bit to 0.  The report writes the first 1024
// values.
void capped_failure_replays(Test const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "the last of 4200 bits is 0", RunCount{500},
                     [](Draw& draw) noexcept { return last_bit_is_zero(draw, 4200); });
        },
        ::fixy::TextView{" 0 0 0 0 0 0 0 0 and 3176 more values\n"});
    pass(test, "  capped_failure_replays: PASSED\n");
}

// A body that draws a second digit until it differs from the first, and
// fails when the first digit is 0.  Each replay of the shrink that reads past
// the end of the words draws zeros, so the second draw would equal the first
// forever.  The zeros end after kMaxWords words, and the shrink ends with
// the first digit 0.
void draw_until_a_change_ends(Test const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            property(test, fixed_plan(test), "a second digit that differs from a first digit of 0", RunCount{500},
                     [](Draw& draw) noexcept {
                         std::uint8_t const first = draw.integer<std::uint8_t>(0, 9);
                         std::uint8_t second = draw.integer<std::uint8_t>(0, 9);
                         while (second == first) {
                             second = draw.integer<std::uint8_t>(0, 9);
                         }
                         return first != 0;
                     });
        },
        ::fixy::TextView{"property: the shrunk input: 0 "});
    pass(test, "  draw_until_a_change_ends: PASSED\n");
}

// The model counts the bits of a word one at a time.
[[nodiscard]] int count_bits_one_at_a_time(std::uint64_t word) noexcept {
    int count = 0;
    for (int bit = 0; bit < 64; ++bit) {
        count += static_cast<int>((word >> bit) & 1U);
    }
    return count;
}

void oracle_agrees(Test const& test, PropertyPlan const& plan) {
    oracle(
        test, plan, "popcount counts the bits", RunCount{2000}, [](Draw& draw) noexcept { return draw.word(); },
        [](std::uint64_t const& word) noexcept { return ::fixy::popcount(word); },
        [](std::uint64_t const& word) noexcept { return count_bits_one_at_a_time(word); });
    pass(test, "  oracle_agrees: PASSED\n");
}

// A model with a defect at the value 7 makes the oracle fail, and the shrink
// finds 7.
void oracle_finds_the_difference(Test const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            oracle(
                test, fixed_plan(test), "a model with a defect at 7", RunCount{5000},
                [](Draw& draw) noexcept { return draw.integer<std::uint32_t>(0, 50); },
                [](std::uint32_t const& value) noexcept { return value; },
                [](std::uint32_t const& value) noexcept { return value == 7 ? 8U : value; });
        },
        ::fixy::TextView{"property: the shrunk input: 7\n"});
    pass(test, "  oracle_finds_the_difference: PASSED\n");
}

}  // namespace

int crucible::test::run_properties(Test const& test, PropertyPlan const& plan) {
    holding_property(test, plan);
    draws_are_deterministic(test);
    first_word_has_the_stated_bits(test);
    plan_reads_the_flags(test);
    plan_refuses_other_arguments(test);
    scale_multiplies_the_count(test);
    draws_stay_in_range(test);
    magnitude_draw_gives_each_size(test);
    float_draw_gives_each_edge(test);
    float_range_stays_inside(test);
    enumerator_and_one_of_draws(test);
    failing_property_shrinks(test);
    list_shrinks_to_its_least_form(test);
    list_of_wide_elements_shrinks_to_its_needed_elements(test);
    magnitude_shrinks_to_the_least_value(test);
    other_draws_shrink(test);
    long_failure_replays(test);
    capped_failure_replays(test);
    draw_until_a_change_ends(test);
    oracle_agrees(test, plan);
    oracle_finds_the_difference(test);
    pass(test, "test_check_property: PASSED\n");
    return 0;
}
