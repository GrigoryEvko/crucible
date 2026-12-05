// Tests of the bit sets of foundation/core/BitSet.h: each verb of BitSet and
// HeapBitSet, the walk in the order of the indexes, the refusal of an id past
// the count, and properties of fixy/check/Property.h against a model of plain
// flags, which shrink a failure to a short sequence of steps.

#include <foundation/core/BitSet.h>

#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>

#include "property_main.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::BitId;
using ::foundation::core::BitSet;
using ::foundation::core::FixedArray;
using ::foundation::core::HeapBitSet;
using ::foundation::core::Index;
using ::foundation::core::mint_bit_set_from_bits;
using ::foundation::core::mint_heap_bit_set;
using ::foundation::core::Quantity;
namespace unit = ::foundation::core::unit;

struct SlotTag final {};
struct OpTag final {};

// The scalar slots of an op: a domain of five keys.
enum class ScalarSlot : std::uint8_t {
    first,
    second,
    third,
    fourth,
    fifth
};

using SlotId = BitId<SlotTag>;
using OpId = ::foundation::core::Id<OpTag, std::uint8_t>;
using Count = Quantity<unit::Element, std::uint32_t>;

// The largest count of a set in the property test.
constexpr std::size_t kModelCapacity = 1024;

[[nodiscard]] HeapBitSet<SlotTag> heap_set_of(std::uint32_t count) noexcept {
    return mint_heap_bit_set<SlotTag>(::foundation::effects::testing::test().alloc, Count{count});
}

// The index raw of a fixed set of N indexes.
template <std::size_t N>
[[nodiscard]] Index<N> index_of(std::size_t raw) noexcept {
    return Index<N>::check(raw).expect("the test gives an index below N");
}

void test_fixed_set_verbs() {
    BitSet<130> set{};
    CRUCIBLE_FATAL_INVARIANT(set.is_empty() && set.size() == 0);
    FixedArray<std::size_t, 7> const positions{0, 63, 64, 127, 128, 129, 64};
    for (std::size_t const raw : positions) {
        set.set(index_of<130>(raw));
    }
    CRUCIBLE_FATAL_INVARIANT(set.size() == 6 && !set.is_empty());
    CRUCIBLE_FATAL_INVARIANT(set.test(index_of<130>(129)) && !set.test(index_of<130>(1)));
    set.reset(index_of<130>(64));
    set.reset(index_of<130>(65));
    CRUCIBLE_FATAL_INVARIANT(set.size() == 5 && !set.test(index_of<130>(64)));
    std::size_t expected_count = 0;
    std::size_t last = 0;
    set.with_keys([&expected_count, &last](auto const& keys) noexcept {
        for (Index<130> const index : keys) {
            CRUCIBLE_FATAL_INVARIANT(expected_count == 0 || index.raw() > last);
            last = index.raw();
            ++expected_count;
        }
    });
    CRUCIBLE_FATAL_INVARIANT(expected_count == 5 && last == 129);
    BitSet<130> const copied = set;
    set.clear();
    CRUCIBLE_FATAL_INVARIANT(set.is_empty() && copied.size() == 5 && !(set == copied));
}

void test_heap_set_verbs() {
    HeapBitSet<SlotTag> set = heap_set_of(130);
    CRUCIBLE_FATAL_INVARIANT(set.extent().raw() == 130 && set.is_empty());
    set.set(SlotId{0});
    set.set(SlotId{64});
    set.set(SlotId{129});
    CRUCIBLE_FATAL_INVARIANT(set.size() == 3 && set.test(SlotId{64}) && !set.test(SlotId{65}));
    set.reset(SlotId{64});
    std::uint32_t const sum = set.with_keys([](auto const& ids) noexcept {
        std::uint32_t total = 0;
        for (SlotId const id : ids) {
            total += id.raw() + 1;
        }
        return total;
    });
    CRUCIBLE_FATAL_INVARIANT(sum == 1 + 130);
    set.clear();
    CRUCIBLE_FATAL_INVARIANT(set.is_empty() && set.size() == 0);

    HeapBitSet<SlotTag> const none = heap_set_of(0);
    HeapBitSet<SlotTag> const fresh{};
    CRUCIBLE_FATAL_INVARIANT(none.extent().raw() == 0 && none.is_empty() && none == fresh);
    none.with_keys([](auto const& ids) noexcept {
        for (SlotId const id : ids) {
            static_cast<void>(id);
            ::foundation::core::fatal("an empty set gives no id to a walk");
        }
    });
}

// Two heap sets of different counts give LengthMismatch for each change, and
// the change writes nothing.  The queries read the two sets as sets of ids.
void test_heap_sets_of_two_counts() {
    HeapBitSet<SlotTag> small = heap_set_of(10);
    HeapBitSet<SlotTag> large = heap_set_of(200);
    small.set(SlotId{3});
    large.set(SlotId{3});
    CRUCIBLE_FATAL_INVARIANT(small == large && large == small);
    CRUCIBLE_FATAL_INVARIANT(small.is_subset_of(large) && large.is_subset_of(small));
    large.set(SlotId{150});
    CRUCIBLE_FATAL_INVARIANT(!(small == large) && small.is_subset_of(large) && !large.is_subset_of(small));
    CRUCIBLE_FATAL_INVARIANT(!small.is_disjoint_from(large) && !large.is_disjoint_from(small));
    CRUCIBLE_FATAL_INVARIANT(small.unite(large).is_err() && small.intersect(large).is_err());
    CRUCIBLE_FATAL_INVARIANT(small.subtract(large).is_err() && small.flip(large).is_err());
    CRUCIBLE_FATAL_INVARIANT(small.size() == 1 && small.test(SlotId{3}));
    small.reset(SlotId{3});
    CRUCIBLE_FATAL_INVARIANT(small.is_disjoint_from(large) && large.is_disjoint_from(small));
}

// A move gives the words to the target and leaves the source empty.
void test_heap_set_moves() {
    HeapBitSet<SlotTag> source = heap_set_of(70);
    source.set(SlotId{69});
    HeapBitSet<SlotTag> target{std::move(source)};
    CRUCIBLE_FATAL_INVARIANT(target.extent().raw() == 70 && target.test(SlotId{69}));
    HeapBitSet<SlotTag> other = heap_set_of(5);
    other = std::move(target);
    CRUCIBLE_FATAL_INVARIANT(other.extent().raw() == 70 && other.size() == 1);
}

// An id at or past the count, an id of the default set, and a read through
// the end cursor of a walk end the process.
void test_refusals(::fixy::TestRunnerCtx const& test) {
    ::foundation::core::TextView const outside{
        "foundation: fatal: a HeapBitSet got an id at or past the count of its mint"};
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            HeapBitSet<SlotTag> const set = heap_set_of(64);
            static_cast<void>(set.test(SlotId{64}));
        },
        outside);
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            HeapBitSet<SlotTag> set = heap_set_of(65);
            set.set(SlotId{0xFFFFFFFFu});
        },
        outside);
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            HeapBitSet<SlotTag> set{};
            set.reset(SlotId{0});
        },
        outside);
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            BitSet<8> set{};
            set.set(index_of<8>(7));
            set.with_keys([](auto const& keys) noexcept { static_cast<void>(*keys.end()); });
        },
        ::foundation::core::TextView{
            "foundation: fatal: a read or a step through the end cursor of a walk of a bit set"});
    HeapBitSet<SlotTag> const control = heap_set_of(64);
    CRUCIBLE_FATAL_INVARIANT(!control.test(SlotId{63}));

    // A key of an enum that no enumerator names, and an id past the positions
    // of a fixed set, end the process too.
    ::foundation::core::TextView const past{"foundation: fatal: a BitSet got a key at or past its count of positions"};
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            BitSet<5, ScalarSlot> slots{};
            slots.set(static_cast<ScalarSlot>(5));
        },
        past);
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            BitSet<16, OpId> const ops{};
            static_cast<void>(ops.test(OpId{16}));
        },
        past);
    BitSet<16, OpId> fixed_control{};
    fixed_control.set(OpId{15});
    CRUCIBLE_FATAL_INVARIANT(fixed_control.test(OpId{15}) && fixed_control.size() == 1);
}

// A set of the scalar slots of an op: its walk gives the slots in order, its
// word goes out and comes back, and a word with a bit past the slots is
// refused.
void test_domain_keys_and_words() {
    BitSet<5, ScalarSlot> slots{};
    slots.set(ScalarSlot::fourth);
    slots.set(ScalarSlot::first);
    slots.set(ScalarSlot::fourth);
    CRUCIBLE_FATAL_INVARIANT(slots.size() == 2 && slots.test(ScalarSlot::first) && !slots.test(ScalarSlot::fifth));
    slots.with_keys([](auto const& keys) noexcept {
        std::uint8_t expected = 0;
        for (ScalarSlot const slot : keys) {
            CRUCIBLE_FATAL_INVARIANT(static_cast<std::uint8_t>(slot) == expected);
            expected = 3;
        }
    });
    std::uint8_t const word = slots.bits();
    CRUCIBLE_FATAL_INVARIANT(word == 0x09u);
    BitSet<5, ScalarSlot> const back =
        mint_bit_set_from_bits<5, ScalarSlot>(word).expect("the word holds no bit past 5");
    bool const is_past_refused = mint_bit_set_from_bits<5, ScalarSlot>(std::uint8_t{0xE0}).is_none();
    CRUCIBLE_FATAL_INVARIANT(back == slots && is_past_refused);
    std::uint16_t const packed = mint_bit_set_from_bits<15>(std::uint16_t{0x7FFF}).expect("fifteen bits fit").bits();
    CRUCIBLE_FATAL_INVARIANT(packed == 0x7FFFu && mint_bit_set_from_bits<15>(std::uint16_t{0x8000}).is_none());
    slots.reset(ScalarSlot::first);
    CRUCIBLE_FATAL_INVARIANT(slots.bits() == 0x08u);
}

// A set keyed by an Index in a role: the walk gives each key in its role and
// in order, and its word goes out and comes back.
struct SlotRole final {};
using SlotKey = ::foundation::core::Side<SlotRole, Index<5>>;

void test_role_keys_and_words() {
    BitSet<5, SlotKey> slots{};
    slots.set(SlotKey{index_of<5>(3)});
    slots.set(SlotKey{index_of<5>(0)});
    CRUCIBLE_FATAL_INVARIANT(slots.size() == 2 && slots.test(SlotKey{index_of<5>(3)})
                             && !slots.test(SlotKey{index_of<5>(4)}));
    std::size_t const walked = slots.with_keys([](auto const& keys) noexcept {
        std::size_t count = 0;
        for (SlotKey const slot : keys) {
            CRUCIBLE_FATAL_INVARIANT(slot.value().raw() == (count == 0 ? 0u : 3u));
            ++count;
        }
        return count;
    });
    BitSet<5, SlotKey> const back =
        mint_bit_set_from_bits<5, SlotKey>(slots.bits()).expect("the word holds no bit past 5");
    CRUCIBLE_FATAL_INVARIANT(walked == 2 && back == slots && slots.bits() == 0x09u);
}

// ── The property test ──────────────────────────────────────────────────────

// The model of a set: one flag for each index below the count.
struct Model {
    FixedArray<bool, kModelCapacity> held{};
    std::size_t count = 0;

    [[nodiscard]] bool at(std::size_t raw) const noexcept {
        return held.at(Index<kModelCapacity>::check(raw).expect("the model holds the index"));
    }
    void put(std::size_t raw, bool value) noexcept {
        held.set(Index<kModelCapacity>::check(raw).expect("the model holds the index"), value);
    }

    // The relations of this model and other: subset and disjoint.
    [[nodiscard]] bool is_subset_of(Model const& other) const noexcept {
        for (std::size_t raw = 0; raw != count; ++raw) {
            if (at(raw) && !other.at(raw)) return false;
        }
        return true;
    }

    [[nodiscard]] bool is_disjoint_from(Model const& other) const noexcept {
        for (std::size_t raw = 0; raw != count; ++raw) {
            if (at(raw) && other.at(raw)) return false;
        }
        return true;
    }
};

// The access of the property test to a fixed set of N indexes.
template <std::size_t N>
struct FixedSide {
    using Set = BitSet<N>;
    static constexpr std::uint32_t count = N;

    [[nodiscard]] static Set make() noexcept { return Set{}; }
    static void set(Set& target, std::size_t raw) noexcept { target.set(index_of<N>(raw)); }
    static void reset(Set& target, std::size_t raw) noexcept { target.reset(index_of<N>(raw)); }
    [[nodiscard]] static bool test(Set const& target, std::size_t raw) noexcept {
        return target.test(index_of<N>(raw));
    }
    static void unite(Set& target, Set const& other) noexcept { target.unite(other); }
    static void intersect(Set& target, Set const& other) noexcept { target.intersect(other); }
    static void subtract(Set& target, Set const& other) noexcept { target.subtract(other); }
    static void flip(Set& target, Set const& other) noexcept { target.flip(other); }
    [[nodiscard]] static std::size_t raw_of(Index<N> index) noexcept { return index.raw(); }
};

// The access of the property test to a heap set of Count ids.
template <std::uint32_t Count>
struct HeapSide {
    using Set = HeapBitSet<SlotTag>;
    static constexpr std::uint32_t count = Count;

    [[nodiscard]] static Set make() noexcept { return heap_set_of(Count); }
    static void set(Set& target, std::size_t raw) noexcept { target.set(SlotId{static_cast<std::uint32_t>(raw)}); }
    static void reset(Set& target, std::size_t raw) noexcept { target.reset(SlotId{static_cast<std::uint32_t>(raw)}); }
    [[nodiscard]] static bool test(Set const& target, std::size_t raw) noexcept {
        return target.test(SlotId{static_cast<std::uint32_t>(raw)});
    }
    static void unite(Set& target, Set const& other) noexcept { target.unite(other).expect("one count"); }
    static void intersect(Set& target, Set const& other) noexcept { target.intersect(other).expect("one count"); }
    static void subtract(Set& target, Set const& other) noexcept { target.subtract(other).expect("one count"); }
    static void flip(Set& target, Set const& other) noexcept { target.flip(other).expect("one count"); }
    [[nodiscard]] static std::size_t raw_of(SlotId id) noexcept { return id.raw(); }
};

// Compares a set with its model: each flag, the count, the walk in the order
// of the indexes, and the bits past the count, which no index reaches and the
// walk must never give.  size() counts each bit of each word, so a bit at or
// past the count makes size() larger than the count of the members.  The walk
// of a BitSet<N> makes its keys with no check (the walk of BitSet.h), so this
// compare after each change is the check that each door keeps the top bits
// clear.  Complexity: O(count).
template <class Side>
[[nodiscard]] bool agrees_with(typename Side::Set const& set, Model const& model) noexcept {
    std::size_t members = 0;
    for (std::size_t raw = 0; raw != model.count; ++raw) {
        if (Side::test(set, raw) != model.at(raw)) return false;
        members += model.at(raw) ? 1uz : 0uz;
    }
    if (set.size() != members || set.is_empty() != (members == 0)) return false;
    bool is_walk_right = true;
    std::size_t const walked = set.with_keys([&model, &is_walk_right](auto const& keys) noexcept {
        std::size_t next = 0;
        std::size_t count = 0;
        for (auto const member : keys) {
            std::size_t const raw = Side::raw_of(member);
            is_walk_right = is_walk_right && raw >= next && raw < model.count && model.at(raw);
            // The loop reads the model only below a member of the model.
            for (std::size_t skipped = next; is_walk_right && skipped != raw; ++skipped) {
                is_walk_right = !model.at(skipped);
            }
            next = raw + 1;
            ++count;
        }
        return count;
    });
    return is_walk_right && walked == members;
}

// One step of the property of two sets: the set that it changes, an index,
// the operation, and the gate of a clear, which clears in one step of eight.
struct SetStep {
    std::uint32_t target = 0;
    std::uint32_t raw = 0;
    std::uint32_t operation = 0;
    std::uint32_t clear_gate = 0;
};

template <class Side>
[[nodiscard]] SetStep draw_set_step(Draw& draw) noexcept {
    SetStep step{};
    step.target = draw.integer<std::uint32_t>(0, 1);
    step.raw = draw.integer<std::uint32_t>(0, Side::count - 1);
    step.operation = draw.integer<std::uint32_t>(0, 15);
    step.clear_gate = draw.integer<std::uint32_t>(0, 7);
    return step;
}

// Applies the operation of one step to the target set and to its model:
// unite, intersect, subtract or flip with the other set, a clear when the
// gate is 0, a reset of the index in five operations of sixteen, and else a
// set of the index.
template <class Side>
void apply_set_step(SetStep const& step, typename Side::Set& target, Model& target_model,
                    typename Side::Set const& other, Model const& other_model) noexcept {
    std::size_t const raw = step.raw;
    switch (step.operation) {
        case 0:
            Side::unite(target, other);
            for (std::size_t at = 0; at != Side::count; ++at)
                target_model.put(at, target_model.at(at) || other_model.at(at));
            break;
        case 1:
            Side::intersect(target, other);
            for (std::size_t at = 0; at != Side::count; ++at)
                target_model.put(at, target_model.at(at) && other_model.at(at));
            break;
        case 2:
            Side::subtract(target, other);
            for (std::size_t at = 0; at != Side::count; ++at)
                target_model.put(at, target_model.at(at) && !other_model.at(at));
            break;
        case 3:
            Side::flip(target, other);
            for (std::size_t at = 0; at != Side::count; ++at)
                target_model.put(at, target_model.at(at) != other_model.at(at));
            break;
        case 4:
            if (step.clear_gate == 0) {
                target.clear();
                for (std::size_t at = 0; at != Side::count; ++at)
                    target_model.put(at, false);
            }
            break;
        case 5:
        case 6:
        case 7:
        case 8:
        case 9:
            Side::reset(target, raw);
            target_model.put(raw, false);
            break;
        default:
            Side::set(target, raw);
            target_model.put(raw, true);
            break;
    }
}

// The most steps of one run, and the count of the runs of each property:
// about 2048 steps, at 32 steps in a run on average.
inline constexpr std::size_t kMaxSetSteps = 64;
inline constexpr std::uint64_t kSetRuns = 64;

// The property: random sets, resets, clears and changes of two sets keep each
// set equal to its model, and the queries agree with the queries of the
// models.  A run draws its steps first, so a failure shrinks to a short
// sequence of steps.
template <class Side>
void expect_property(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan, ::foundation::core::TextView name) {
    property(test, plan, name, RunCount{kSetRuns}, [](Draw& draw) noexcept {
        ::foundation::core::FixedList<SetStep, kMaxSetSteps> const steps =
            draw.list<kMaxSetSteps>([](Draw& inner) noexcept { return draw_set_step<Side>(inner); });
        typename Side::Set first = Side::make();
        typename Side::Set second = Side::make();
        Model first_model{};
        Model second_model{};
        first_model.count = Side::count;
        second_model.count = Side::count;
        for (SetStep const& step : steps) {
            bool const is_first = step.target == 0;
            typename Side::Set& target = is_first ? first : second;
            Model& target_model = is_first ? first_model : second_model;
            typename Side::Set const& other = is_first ? second : first;
            Model const& other_model = is_first ? second_model : first_model;
            apply_set_step<Side>(step, target, target_model, other, other_model);
            if (!agrees_with<Side>(first, first_model) || !agrees_with<Side>(second, second_model)) return false;
            bool const is_first_inside = first_model.is_subset_of(second_model);
            bool const is_second_inside = second_model.is_subset_of(first_model);
            if (first.is_subset_of(second) != is_first_inside || second.is_subset_of(first) != is_second_inside
                || first.is_disjoint_from(second) != first_model.is_disjoint_from(second_model)
                || (first == second) != (is_first_inside && is_second_inside)) {
                return false;
            }
        }
        return true;
    });
}

// The property of the one door from a word, mint_bit_set_from_bits: a word
// with a bit at or past N gives no set, and each other word gives the set of
// its bits, whose size() is the popcount of the word.  So no set that the door
// gives holds a bit at or past N.  A word of each magnitude has its bits past
// N clear in about half of the words of a narrow set.
template <std::size_t N>
void expect_mint_from_bits_keeps_top_bits_clear(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan,
                                                ::foundation::core::TextView name) {
    using Word = decltype(BitSet<N>{}.bits());
    constexpr std::size_t bits_of_word = sizeof(Word) * 8;
    property(test, plan, name, RunCount{4096}, [](Draw& draw) noexcept {
        Word const word = draw.magnitude<Word>();
        bool has_top_bit = false;
        if constexpr (N < bits_of_word) {
            has_top_bit = (std::uint64_t{word} >> N) != 0;
        }
        auto const minted = mint_bit_set_from_bits<N>(word);
        bool const is_set_of_the_word = minted.match(
            [word](BitSet<N> const& set) noexcept {
                return set.size() == static_cast<std::size_t>(::foundation::core::popcount(std::uint64_t{word}))
                    && set.bits() == word;
            },
            []() noexcept { return true; });
        return minted.is_some() == !has_top_bit && is_set_of_the_word;
    });
}

void test_sets_agree_with_the_model(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    expect_mint_from_bits_keeps_top_bits_clear<1>(test, plan, "the set of a word of a BitSet of 1");
    expect_mint_from_bits_keeps_top_bits_clear<5>(test, plan, "the set of a word of a BitSet of 5");
    expect_mint_from_bits_keeps_top_bits_clear<8>(test, plan, "the set of a word of a BitSet of 8");
    expect_mint_from_bits_keeps_top_bits_clear<15>(test, plan, "the set of a word of a BitSet of 15");
    expect_mint_from_bits_keeps_top_bits_clear<33>(test, plan, "the set of a word of a BitSet of 33");
    expect_mint_from_bits_keeps_top_bits_clear<63>(test, plan, "the set of a word of a BitSet of 63");
    expect_mint_from_bits_keeps_top_bits_clear<64>(test, plan, "the set of a word of a BitSet of 64");
    expect_property<FixedSide<1>>(test, plan, "two BitSets of 1 agree with the model");
    expect_property<FixedSide<5>>(test, plan, "two BitSets of 5 agree with the model");
    expect_property<FixedSide<8>>(test, plan, "two BitSets of 8 agree with the model");
    expect_property<FixedSide<15>>(test, plan, "two BitSets of 15 agree with the model");
    expect_property<FixedSide<16>>(test, plan, "two BitSets of 16 agree with the model");
    expect_property<FixedSide<33>>(test, plan, "two BitSets of 33 agree with the model");
    expect_property<FixedSide<63>>(test, plan, "two BitSets of 63 agree with the model");
    expect_property<FixedSide<64>>(test, plan, "two BitSets of 64 agree with the model");
    expect_property<FixedSide<65>>(test, plan, "two BitSets of 65 agree with the model");
    expect_property<FixedSide<130>>(test, plan, "two BitSets of 130 agree with the model");
    expect_property<HeapSide<1>>(test, plan, "two HeapBitSets of 1 agree with the model");
    expect_property<HeapSide<63>>(test, plan, "two HeapBitSets of 63 agree with the model");
    expect_property<HeapSide<64>>(test, plan, "two HeapBitSets of 64 agree with the model");
    expect_property<HeapSide<65>>(test, plan, "two HeapBitSets of 65 agree with the model");
    expect_property<HeapSide<130>>(test, plan, "two HeapBitSets of 130 agree with the model");
    expect_property<HeapSide<1000>>(test, plan, "two HeapBitSets of 1000 agree with the model");
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    test_fixed_set_verbs();
    test_heap_set_verbs();
    test_heap_sets_of_two_counts();
    test_heap_set_moves();
    test_refusals(test);
    test_domain_keys_and_words();
    test_role_keys_and_words();
    test_sets_agree_with_the_model(test, plan);
    return 0;
}
