// Tests of foundation/core/Scalar.h at run time: enum_from gives an
// enumerator for each value of an enumerator and no value for each other
// value, and decode refuses each source whose bytes hold a bool other than
// 0 or 1, or a value of a closed enumeration that names no enumerator.  An
// open enumeration takes each value.  The loops go over each value of the
// small types.  for_each_field reads each member of a class, the private
// members too, in the order of the declarations.
// for_each_base reads each direct base of a class in the same order.  The
// drawn words of the decode of a niche and of bit_cast come from properties
// of fixy/check/Property.h, which shrink a failure to a small word.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Scalar.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include "property_main.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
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
using ::foundation::core::bit_cast;
using ::foundation::core::decode;
using ::foundation::core::enum_from;
using ::foundation::core::for_each_base;
using ::foundation::core::for_each_field;
using ::foundation::os::Errno;

enum class Contiguous : std::uint8_t {
    first = 3,
    second,
    third
};
enum class Shifted : std::int8_t {
    low = -3,
    middle = -2,
    high = -1
};
enum class Gapped : std::uint8_t {
    first = 1,
    second = 5,
    third = 64
};
enum class Unsorted : std::uint8_t {
    third = 9,
    first = 1,
    second = 4
};
enum class Wide : std::uint16_t {
    first = 1,
    second = 300,
    third = 60000
};
enum class Extremes : std::int64_t {
    lowest = INT64_MIN,
    zero = 0,
    highest = INT64_MAX
};

struct Flagged {
    bool is_ready = false;
    Contiguous phase = Contiguous::first;
};
struct Header {
    Shifted level = Shifted::low;
    std::uint8_t count = 0;
};
struct Nested : Header {
    Flagged flags{};
    std::uint16_t word = 0;
};
struct Triple {
    std::uint16_t first = 0;
    std::uint16_t second = 0;
    std::uint16_t third = 0;
};
struct Words {
    std::uint64_t low = 0;
    std::uint64_t high = 0;
};

// A word whose highest value is the empty value of its niche, through the
// members of the niche protocol, and a class that holds one beside a bool.
struct NicheWord {
    std::uint32_t value = 0;

    [[nodiscard]] static constexpr NicheWord niche_empty(::foundation::core::niche_key<NicheWord> const&) noexcept {
        return NicheWord{0xFFFFFFFFu};
    }
    [[nodiscard]] constexpr bool is_niche_empty(::foundation::core::niche_key<NicheWord> const&) const noexcept {
        return value == 0xFFFFFFFFu;
    }
};
struct FlaggedWord {
    NicheWord word{};
    bool is_ready = false;
};

// An open enumeration, and a class that holds it beside a closed one.
enum class[[= ::foundation::core::open_values{}]] Code : std::uint16_t {
    one = 1,
    two = 2
};
struct CodeAndPhase {
    Code code = Code::one;
    Contiguous phase = Contiguous::first;
    std::uint8_t count = 0;
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[decode-walks-array]: decode walks a C array of enumerations, the array form of a quarantined type")
struct Lanes {
    Contiguous lanes[4]{};
};
struct FlaggedPair {
    Flagged pair[2];
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The value, through a call that the optimizer cannot read, so each decode
// of a loop runs at run time.
template <class T>
[[gnu::noipa, nodiscard]] T opaque(T value) noexcept {
    return value;
}

// enum_from gives exactly the values of the enumerators, and each one maps
// to its enumerator.
template <class E, class Underlying>
void expect_names(Underlying raw, bool is_enumerator) {
    auto const named = enum_from<E>(opaque(static_cast<std::underlying_type_t<E>>(raw)));
    CRUCIBLE_TEST_ASSERT(kTest, named.is_some() == is_enumerator);
    if (is_enumerator) {
        CRUCIBLE_TEST_ASSERT(kTest,
                             std::to_underlying(enum_from<E>(static_cast<std::underlying_type_t<E>>(raw)).value_or(E{}))
                                 == static_cast<std::underlying_type_t<E>>(raw));
    }
}

void test_enum_from_gives_exactly_the_enumerators() {
    for (int raw = -128; raw <= 127; ++raw)
        expect_names<Shifted>(raw, raw >= -3 && raw <= -1);
    for (int raw = 0; raw <= 255; ++raw) {
        expect_names<Contiguous>(raw, raw >= 3 && raw <= 5);
        expect_names<Gapped>(raw, raw == 1 || raw == 5 || raw == 64);
        expect_names<Unsorted>(raw, raw == 1 || raw == 4 || raw == 9);
    }
    for (int raw = 0; raw <= 65535; ++raw)
        expect_names<Wide>(raw, raw == 1 || raw == 300 || raw == 60000);
    expect_names<Extremes>(INT64_MIN, true);
    expect_names<Extremes>(INT64_MIN + 1, false);
    expect_names<Extremes>(std::int64_t{-1}, false);
    expect_names<Extremes>(std::int64_t{0}, true);
    expect_names<Extremes>(std::int64_t{1}, false);
    expect_names<Extremes>(INT64_MAX - 1, false);
    expect_names<Extremes>(INT64_MAX, true);
}

// A bool takes only the bytes 0 and 1.  A byte of 2 gives no value, and no
// bool with that byte ever exists.
void test_decode_bool_takes_only_zero_and_one() {
    for (unsigned raw = 0; raw <= 255; ++raw) {
        auto const decoded = decode<bool>(opaque(static_cast<std::uint8_t>(raw)));
        CRUCIBLE_TEST_ASSERT(kTest, decoded.is_some() == (raw <= 1));
        if (raw <= 1)
            CRUCIBLE_TEST_ASSERT(kTest, decode<bool>(static_cast<std::uint8_t>(raw)).value_or(raw == 0) == (raw == 1));
    }
}

// A value between two enumerators names no enumerator.
void test_decode_refuses_a_value_between_enumerators() {
    for (unsigned raw = 0; raw <= 255; ++raw) {
        bool const is_enumerator = raw == 1 || raw == 5 || raw == 64;
        CRUCIBLE_TEST_ASSERT(kTest, decode<Gapped>(opaque(static_cast<std::uint8_t>(raw))).is_some() == is_enumerator);
    }
}

// The first byte is the bool and the second byte is the enumeration, so
// each of the 65536 patterns is checked against the two rules.
void test_decode_checks_each_part_of_a_class() {
    for (unsigned raw = 0; raw <= 65535; ++raw) {
        unsigned const flag = raw & 0xFFU;
        unsigned const phase = raw >> 8;
        bool const is_value = flag <= 1 && phase >= 3 && phase <= 5;
        CRUCIBLE_TEST_ASSERT(kTest, decode<Flagged>(opaque(static_cast<std::uint16_t>(raw))).is_some() == is_value);
    }
}

// A base and a nested member are checked at their offsets, and the value
// keeps each byte.
void test_decode_checks_a_base_and_a_nested_member() {
    Nested const nested = decode<Nested>(opaque(Triple{0x09FE, 0x0501, 0x1234})).expect("each part names a value");
    CRUCIBLE_TEST_ASSERT(kTest, nested.level == Shifted::middle);
    CRUCIBLE_TEST_ASSERT(kTest, nested.count == 9);
    CRUCIBLE_TEST_ASSERT(kTest, nested.flags.is_ready);
    CRUCIBLE_TEST_ASSERT(kTest, nested.flags.phase == Contiguous::third);
    CRUCIBLE_TEST_ASSERT(kTest, nested.word == 0x1234);
    // A level of 5 in the base, a bool of 3, and a phase of 6 in the member.
    CRUCIBLE_TEST_ASSERT(kTest, decode<Nested>(opaque(Triple{0x0905, 0x0501, 0x1234})).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, decode<Nested>(opaque(Triple{0x09FE, 0x0503, 0x1234})).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, decode<Nested>(opaque(Triple{0x09FE, 0x0601, 0x1234})).is_none());
    // The count and the word take each value.
    CRUCIBLE_TEST_ASSERT(kTest, decode<Nested>(opaque(Triple{0xFFFE, 0x0300, 0xFFFF})).is_some());
}

// Each element of an array is checked: an array of enumerations, and an
// array of classes.
void test_decode_checks_each_element_of_an_array() {
    Lanes const lanes = decode<Lanes>(opaque(std::uint32_t{0x05040303})).expect("each lane names an enumerator");
    CRUCIBLE_TEST_ASSERT(kTest, lanes.lanes[0] == Contiguous::first && lanes.lanes[1] == Contiguous::first);
    CRUCIBLE_TEST_ASSERT(kTest, lanes.lanes[2] == Contiguous::second && lanes.lanes[3] == Contiguous::third);
    for (std::uint32_t lane = 0; lane < 4; ++lane) {
        std::uint32_t const shift = 8 * lane;
        std::uint32_t const others = std::uint32_t{0x05040303} & ~(std::uint32_t{0xFF} << shift);
        for (std::uint32_t raw = 0; raw <= 255; ++raw) {
            bool const is_enumerator = raw >= 3 && raw <= 5;
            CRUCIBLE_TEST_ASSERT(kTest, decode<Lanes>(opaque(others | (raw << shift))).is_some() == is_enumerator);
        }
    }
    // Bytes: is_ready, phase, is_ready, phase.
    CRUCIBLE_TEST_ASSERT(kTest, decode<FlaggedPair>(opaque(std::uint32_t{0x04010300})).is_some());
    CRUCIBLE_TEST_ASSERT(kTest, decode<FlaggedPair>(opaque(std::uint32_t{0x04020300})).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, decode<FlaggedPair>(opaque(std::uint32_t{0x07010300})).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, decode<FlaggedPair>(opaque(std::uint32_t{0x04010200})).is_none());
}

// A type with no bool and no enumeration takes each bit pattern, and keeps
// it.
void test_decode_keeps_each_bit_pattern_of_a_plain_type() {
    Words const words = decode<Words>(opaque(Words{0x0123456789ABCDEF, 0xFEDCBA9876543210})).expect("two words");
    CRUCIBLE_TEST_ASSERT(kTest, words.low == 0x0123456789ABCDEF && words.high == 0xFEDCBA9876543210);
    // The steps reach each sign, zero, denormals, infinities and NaN payloads.
    for (std::uint32_t step = 0; step < 4096; ++step) {
        CRUCIBLE_TEST_ASSERT(kTest, decode<float>(opaque(step * std::uint32_t{0x00100401})).is_some());
        CRUCIBLE_TEST_ASSERT(kTest,
                             decode<double>(opaque(std::uint64_t{step} * std::uint64_t{0x0010040100100401})).is_some());
    }
    CRUCIBLE_TEST_ASSERT(kTest, decode<float>(opaque(std::uint32_t{0x7FC00001})).is_some());
    CRUCIBLE_TEST_ASSERT(kTest, decode<double>(opaque(std::uint64_t{0x7FF0000000000001})).is_some());
}

// The empty value of a niche gives no value, as the whole To and as a part,
// and each other value of the word decodes.  The bool beside the part is
// checked too.
void test_decode_refuses_the_empty_value_of_a_niche(PropertyPlan const& plan) {
    CRUCIBLE_TEST_ASSERT(kTest, decode<NicheWord>(opaque(std::uint32_t{0xFFFFFFFFu})).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, decode<NicheWord>(opaque(std::uint32_t{0xFFFFFFFEu})).is_some());
    CRUCIBLE_TEST_ASSERT(kTest, decode<NicheWord>(opaque(std::uint32_t{0})).expect("0 is no empty value").value == 0);
    property(kTest, plan, "decode of a word beside a bool refuses the empty word and a bad bool", RunCount{100000},
             [](Draw& draw) noexcept {
                 std::uint32_t const word = draw.integer<std::uint32_t>(0, 0xFFFFFFFFu);
                 std::uint64_t const flag = draw.integer<std::uint64_t>(0, 2);
                 std::uint64_t const bits = (flag << 32) | word;
                 bool const is_value = flag <= 1 && word != 0xFFFFFFFFu;
                 return decode<FlaggedWord>(opaque(bits)).is_some() == is_value;
             });
    CRUCIBLE_TEST_ASSERT(kTest, decode<FlaggedWord>(opaque(std::uint64_t{0x00000001FFFFFFFF})).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, decode<FlaggedWord>(opaque(std::uint64_t{0x00000000FFFFFFFF})).is_none());
}

// An open enumeration takes each value of its underlying type: decode,
// enum_from and bit_cast give each number of 16 bits, the numbers that no
// enumerator names too.  A closed part beside it is still checked.
void test_open_enumeration_takes_each_value() {
    for (unsigned raw = 0; raw <= 65535; ++raw) {
        std::uint16_t const word = opaque(static_cast<std::uint16_t>(raw));
        CRUCIBLE_TEST_ASSERT(kTest, std::to_underlying(decode<Code>(word).value_or(Code::one)) == word);
        CRUCIBLE_TEST_ASSERT(kTest, std::to_underlying(enum_from<Code>(word)) == word);
        CRUCIBLE_TEST_ASSERT(kTest, std::to_underlying(bit_cast<Code>(word)) == word);
        CRUCIBLE_TEST_ASSERT(kTest, std::to_underlying(decode<Errno>(word).value_or(Errno::eperm)) == word);
        CRUCIBLE_TEST_ASSERT(kTest, std::to_underlying(enum_from<Errno>(word)) == word);
    }
    // The low half is the open code, and the byte above it is the closed
    // phase.  Each code decodes, and only a phase from 3 to 5.
    for (unsigned phase = 0; phase <= 255; ++phase) {
        std::uint32_t const bits = opaque((std::uint32_t{phase} << 16) | 0xBEEFu);
        bool const is_value = phase >= 3 && phase <= 5;
        CRUCIBLE_TEST_ASSERT(kTest, decode<CodeAndPhase>(bits).is_some() == is_value);
    }
}

// bit_cast keeps each bit, and a float source is a source: each pattern
// goes to a word and back.
void test_bit_cast_keeps_each_bit(PropertyPlan const& plan) {
    property(kTest, plan, "bit_cast keeps each bit of a word", RunCount{100000}, [](Draw& draw) noexcept {
        std::uint64_t const wide = draw.word();
        std::uint32_t const narrow = draw.integer<std::uint32_t>(0, 0xFFFFFFFFu);
        double const as_double = bit_cast<double>(opaque(wide));
        float const as_float = bit_cast<float>(opaque(narrow));
        return bit_cast<std::uint64_t>(opaque(as_double)) == wide && bit_cast<std::uint32_t>(opaque(as_float)) == narrow
            && decode<std::uint64_t>(opaque(as_double)).expect("each bit of a double is a value bit") == wide;
    });
}

// A class whose members are private, as the value of a strong id is.
class PrivateTriple {
public:
    PrivateTriple(std::uint32_t first, std::uint16_t second, bool third) noexcept
        : first_{first}, second_{second}, third_{third} {}

private:
    std::uint32_t first_ = 0;
    std::uint16_t second_ = 0;
    bool third_ = false;
};
struct Empty {};
// One member of its own beside the two members of a base.
struct WordsAndTail : Words {
    std::uint8_t tail = 0;
};
struct HalvesOfAWord {
    std::uint32_t low : 16 = 0;
    std::uint32_t high : 16 = 0;
};
// Two bases: the second one is private, and it is at an offset of 16 bytes.
struct WordsThenPrivate : Words, private PrivateTriple {
    WordsThenPrivate(Words words, PrivateTriple triple) noexcept : Words{words}, PrivateTriple{triple} {}

    std::uint8_t tail = 0;
};

// The bytes of a value, as a copy of its bits reads them.
template <class T>
using BytesOf = ::fixy::FixedArray<std::byte, sizeof(T)>;
template <class T>
[[nodiscard]] BytesOf<T> read_bytes(T const& value) noexcept {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[bytes-of-equal-values]: the test reads the bytes of equal values that no door reads")
    return __builtin_bit_cast(BytesOf<T>, value);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}
template <class T>
[[nodiscard]] bool have_same_bytes(T const& left, T const& right) noexcept {
    return read_bytes(left) == read_bytes(right);
}

// Each bit of a full bit-field, of a filled sum and of a list of words has a
// name (the check file of ByteFacts.h holds that), and two equal values have the
// same bytes.  The second bit-field and the second sum held other bits before,
// so a bit that a write leaves alone would show as a difference.
//
// A list keeps this property only until an element leaves it, because a slot
// past the count can keep what it held.  So a name for each bit is not enough to
// read a value from its bytes.  decode and bit_cast also ask for a plain type
// (is_plain_at), and they refuse each of these three.
void test_equal_values_with_no_padding_bit() {
    using Sum = ::fixy::OneOf<std::uint64_t, std::uint32_t>;
    using List = ::fixy::FixedList<std::uint32_t, 4>;
    static_assert(!::fixy::DecodableFrom<std::uint32_t, HalvesOfAWord> && !::fixy::DecodableFrom<Words, Sum>
                  && !::fixy::DecodableFrom<BytesOf<List>, List>);

    HalvesOfAWord const halves{opaque(std::uint16_t{5}), opaque(std::uint16_t{6})};
    HalvesOfAWord changed_halves{opaque(std::uint16_t{0xFFFF}), opaque(std::uint16_t{0xFFFF})};
    changed_halves.low = opaque(std::uint16_t{5});
    changed_halves.high = opaque(std::uint16_t{6});
    CRUCIBLE_TEST_ASSERT(kTest, have_same_bytes(halves, changed_halves));

    Sum const sum{opaque(std::uint32_t{7})};
    Sum changed_sum{opaque(~std::uint64_t{0})};
    CRUCIBLE_TEST_ASSERT(kTest, !have_same_bytes(sum, changed_sum));
    changed_sum = Sum{opaque(std::uint32_t{7})};
    CRUCIBLE_TEST_ASSERT(kTest, sum == changed_sum && have_same_bytes(sum, changed_sum));

    List list{};
    List other_list{};
    CRUCIBLE_TEST_ASSERT(kTest, list.append(opaque(1U)).is_ok() && other_list.append(opaque(1U)).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, list == other_list && have_same_bytes(list, other_list));
}

// A float of two bytes has no padding bit, so it is a source of a bit copy.  Each
// of its patterns goes to a word and back.  The word goes around one time.
void test_bit_cast_keeps_each_bit_of_a_half_float() {
    static_assert(::fixy::DecodableFrom<std::uint16_t, _Float16>);
    std::uint32_t patterns = 0;
    std::uint16_t word = 0;
    do {
        CRUCIBLE_TEST_ASSERT(kTest, bit_cast<std::uint16_t>(opaque(bit_cast<_Float16>(opaque(word)))) == word);
        ++patterns;
        ++word;
    } while (word != 0);
    CRUCIBLE_TEST_ASSERT(kTest, patterns == 65536);
}

// A field as a word: a bool as 0 or 1, and an integer as its value.
template <class F>
[[nodiscard]] std::uint64_t word_of(F field) noexcept {
    if constexpr (std::is_same_v<F, bool>) {
        return field ? std::uint64_t{1} : std::uint64_t{0};
    } else {
        return ::foundation::core::widen<std::uint64_t>(field);
    }
}

// The fields of object in the order of the walk, as decimal digit groups of
// three, and the count of the calls.  Two orders of one set of values give
// two different folds.
template <class T>
[[nodiscard]] std::uint64_t fold_fields(T const& object, std::size_t& calls) noexcept {
    std::uint64_t fold = 0;
    for_each_field(object, [&](auto const& field) noexcept {
        static_assert(std::is_const_v<std::remove_reference_t<decltype(field)>>);
        fold = fold * 1000 + word_of(field);
        ++calls;
    });
    return fold;
}

// The walk reads each private member one time, in the order of the
// declarations.
void test_for_each_field_reads_private_members_in_order() {
    std::size_t calls = 0;
    PrivateTriple const first{opaque(std::uint32_t{7}), opaque(std::uint16_t{9}), opaque(true)};
    CRUCIBLE_TEST_ASSERT(kTest, fold_fields(first, calls) == 7009001);
    CRUCIBLE_TEST_ASSERT(kTest, calls == 3);
    calls = 0;
    PrivateTriple const second{opaque(std::uint32_t{9}), opaque(std::uint16_t{7}), opaque(false)};
    CRUCIBLE_TEST_ASSERT(kTest, fold_fields(second, calls) == 9007000);
    CRUCIBLE_TEST_ASSERT(kTest, calls == 3);
}

// A class with no member gives no call.
void test_for_each_field_gives_no_call_for_an_empty_class() {
    std::size_t calls = 0;
    CRUCIBLE_TEST_ASSERT(kTest, fold_fields(Empty{}, calls) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, calls == 0);
}

// A member of a base is no member of the class.  A bit-field gives its
// value through a temporary that lives for the call.
void test_for_each_field_reads_own_members_and_bit_fields() {
    std::size_t calls = 0;
    WordsAndTail object{};
    object.low = 1;
    object.high = 2;
    object.tail = opaque(std::uint8_t{3});
    CRUCIBLE_TEST_ASSERT(kTest, fold_fields(object, calls) == 3);
    CRUCIBLE_TEST_ASSERT(kTest, calls == 1);
    calls = 0;
    HalvesOfAWord halves{};
    halves.low = opaque(std::uint16_t{5});
    halves.high = opaque(std::uint16_t{6});
    CRUCIBLE_TEST_ASSERT(kTest, fold_fields(halves, calls) == 5006);
    CRUCIBLE_TEST_ASSERT(kTest, calls == 2);
}

// The walk of the bases reads each direct base one time, in the order of the
// declarations: a private base at an offset that is not zero too.  A class
// with no base gives no call.
void test_for_each_base_reads_each_base_in_order() {
    WordsThenPrivate const object{Words{opaque(std::uint64_t{1}), opaque(std::uint64_t{2})},
                                  PrivateTriple{opaque(std::uint32_t{7}), opaque(std::uint16_t{9}), opaque(true)}};
    std::uint64_t fold = 0;
    std::size_t bases = 0;
    for_each_base(object, [&](auto const& base) noexcept {
        static_assert(std::is_const_v<std::remove_reference_t<decltype(base)>>);
        std::size_t calls = 0;
        fold = fold * 10000000 + fold_fields(base, calls);
        ++bases;
    });
    CRUCIBLE_TEST_ASSERT(kTest, fold == std::uint64_t{1002} * 10000000 + 7009001);
    CRUCIBLE_TEST_ASSERT(kTest, bases == 2);
    bases = 0;
    for_each_base(PrivateTriple{opaque(std::uint32_t{1}), opaque(std::uint16_t{2}), opaque(false)},
                  [&](auto const&) noexcept { ++bases; });
    CRUCIBLE_TEST_ASSERT(kTest, bases == 0);
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& /*test*/, PropertyPlan const& plan) {
    test_enum_from_gives_exactly_the_enumerators();
    test_decode_bool_takes_only_zero_and_one();
    test_decode_refuses_a_value_between_enumerators();
    test_decode_checks_each_part_of_a_class();
    test_decode_checks_a_base_and_a_nested_member();
    test_decode_checks_each_element_of_an_array();
    test_decode_keeps_each_bit_pattern_of_a_plain_type();
    test_decode_refuses_the_empty_value_of_a_niche(plan);
    test_open_enumeration_takes_each_value();
    test_bit_cast_keeps_each_bit(plan);
    test_equal_values_with_no_padding_bit();
    test_bit_cast_keeps_each_bit_of_a_half_float();
    test_for_each_field_reads_private_members_in_order();
    test_for_each_field_gives_no_call_for_an_empty_class();
    test_for_each_field_reads_own_members_and_bit_fields();
    test_for_each_base_reads_each_base_in_order();
    ::fixy::check::pass(kTest, "test_core_scalar: all tests passed\n");
    return 0;
}
