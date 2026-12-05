// Tests of foundation/core/Id.h at run time: an Option of an Id is empty only
// for the highest word, decode of a word gives the id or no value, and the
// order of two ids is the order of their words.  A Digest takes each word.
// The drawn words come from properties of fixy/check/Property.h, which
// shrink a failure to a small word.

#include <foundation/core/Id.h>
#include <foundation/core/Scalar.h>

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>
#include <foundation/Platform.h>

#include "property_main.h"

#include <compare>
#include <cstdint>

namespace {

namespace core = ::foundation::core;
using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using Test = ::fixy::TestRunnerCtx;
using SlotId = core::Id<struct SlotTag, std::uint32_t>;
using MetaId = core::Id<struct MetaTag, std::uint64_t>;
using SchemaDigest = core::Digest<struct SchemaTag>;

template <class T>
[[gnu::noipa, nodiscard]] T opaque(T value) noexcept {
    return value;
}

void test_decode_of_each_word(Test const& test, PropertyPlan const& plan) {
    property(test, plan, "decode of a word gives an id unless the word is the highest", RunCount{100000},
             [](Draw& draw) noexcept {
                 std::uint64_t const wide = draw.word();
                 std::uint32_t const narrow = draw.integer<std::uint32_t>(0, 0xFFFFFFFFu);
                 return core::decode<SlotId>(opaque(narrow)).is_some() == (narrow != 0xFFFFFFFFu)
                     && core::decode<MetaId>(opaque(wide)).is_some() == (wide != ~std::uint64_t{0})
                     && core::decode<SchemaDigest>(opaque(wide)).is_some();
             });
    CRUCIBLE_FATAL_INVARIANT(core::decode<SlotId>(opaque(std::uint32_t{0xFFFFFFFFu})).is_none());
    CRUCIBLE_FATAL_INVARIANT(core::decode<MetaId>(opaque(~std::uint64_t{0})).is_none());
    SlotId const decoded = core::decode<SlotId>(opaque(std::uint32_t{41})).expect("41 is no empty value");
    CRUCIBLE_FATAL_INVARIANT(decoded == SlotId{41} && decoded.raw() == 41);
}

void test_order_is_the_order_of_the_words(Test const& test, PropertyPlan const& plan) {
    property(test, plan, "the order of two ids is the order of their words", RunCount{100000}, [](Draw& draw) noexcept {
        std::uint32_t const left = draw.integer<std::uint32_t>(0, 0xFFFFFFFFu);
        std::uint32_t const right = draw.integer<std::uint32_t>(0, 0xFFFFFFFFu);
        SlotId const first{opaque(left)};
        SlotId const second{opaque(right)};
        SchemaDigest const digest{opaque(std::uint64_t{left})};
        return std::is_lt(first <=> second) == (left < right) && (first == second) == (left == right)
            && digest.raw() == left;
    });
}

// An Option of an Id holds the id, and its empty state is the highest word.
void test_option_of_an_id() {
    core::Option<SlotId> const full = core::Option<SlotId>::some(SlotId{opaque(std::uint32_t{0xFFFFFFFEu})});
    CRUCIBLE_FATAL_INVARIANT(full.is_some());
    core::Option<SlotId> const empty{core::none};
    CRUCIBLE_FATAL_INVARIANT(empty.is_none());
    static_assert(sizeof(core::Option<SlotId>) == sizeof(std::uint32_t));
}

// decode of each word of a Word gives no value exactly for the highest word,
// and an Option of each other id holds it.  The twin of the proof of the
// check file of Id.h (test/layer/checks/foundation/core/Id.cpp), which reads
// each word of 8 bits at compile time.  Linear in the words.
template <class Word>
void expect_each_short_word() {
    using ShortId = core::Id<struct ShortTag, Word>;
    std::uint32_t const highest = core::max_of<Word>;
    for (std::uint32_t raw = 0; raw <= highest; ++raw) {
        auto const word = static_cast<Word>(raw);
        bool const is_id = raw != highest;
        CRUCIBLE_FATAL_INVARIANT(core::decode<ShortId>(opaque(word)).is_some() == is_id);
        if (is_id) {
            core::Option<ShortId> const held = core::Option<ShortId>::some(ShortId{opaque(word)});
            CRUCIBLE_FATAL_INVARIANT(held.is_some_and([word](ShortId id) noexcept { return id.raw() == word; }));
        }
    }
}

void test_decode_of_each_short_word() {
    expect_each_short_word<std::uint8_t>();
    expect_each_short_word<std::uint16_t>();
}

}  // namespace

int crucible::test::run_properties(Test const& test, PropertyPlan const& plan) {
    test_decode_of_each_word(test, plan);
    test_decode_of_each_short_word();
    test_order_is_the_order_of_the_words(test, plan);
    test_option_of_an_id();
    return 0;
}
