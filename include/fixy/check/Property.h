#pragma once

// The property tests of the Check family (fixy/check/Check.h).
//
//   property(test, plan, name, count, body)
//                         runs body on count runs of the inputs of Philox,
//                         and shrinks a failure to a minimal input
//   oracle(test, plan, name, count, generate, family, model)
//                         a property: the operation of a family and its
//                         model give the same result on each generated input
//   mint_property_plan(test, flags)
//                         the plan of the runs of one test process: the seed
//                         of the search and the scale of each count
//   read_plan_flags(arguments)
//                         the arguments of main after the name of the program
//   RunCount              the count of the runs of a property
//   Draw                  the source of the inputs of one run
//
// Plan
//   The program of a property test takes two flags through the argument
//   door of fixy/os/Args.h:
//     --seed=S   S is a word of 64 bits, decimal or "0x" and hexadecimal
//                digits (foundation/core/Parse.h).  The key of each property
//                takes S
//     --scale=K  K is at least 1.  Each property runs K times its count
//   With no flag, the seed is 0 and the scale is 1, so a run of ctest runs
//   the stated count of each property.  Each other argument, a second copy
//   of a flag, a value that is no integer and a scale of 0 end the process
//   with the argument.  When a flag is given, the plan writes the line
//   "property: the plan --seed=0x... --scale=K" to standard error.  The
//   search of `loop evidence run search` gives the two flags, and it refuses
//   the slice of a test that does not write that line
//   (utils/assay/loop/evidence/search.py).
//
// Key and words
//   The key of a property is the SipHash-2-4 tag of its name under a fixed
//   public key (foundation/core/SipHash.h), XOR the seed of the plan.  So a
//   rename gives the property a new stream of inputs.  Run r takes its words
//   of 64 bits from the Philox4x32-10 blocks of the key and the counters
//   (b, r) for b = 0, 1, 2 and so on (foundation/core/Philox.h).  Each block
//   gives two words.  So the same name, plan and run give the same inputs on
//   each host, thread count and ISA level.
//
// Draws
//   A body takes a Draw and gives true when the property holds.  Each draw
//   takes one or more words:
//     word()                      a word of 64 bits
//     integer(low, high)          an integer of the range
//     magnitude<T>()              an integer of T of each magnitude: a
//                                 small value is as frequent as a large one
//     boolean()                   a bool
//     floating<T>()               each value of a float or a double, with
//                                 the 16 edge values in about half of the
//                                 draws
//     floating(range)             a value of a Bounds of a float or a
//                                 double, with the edge values of the range
//     list<N>(element)            a FixedList of 0 to N elements
//     enumerator<E>()             one enumerator of E
//     one_of(arms...)             the value of one arm, as a OneOf
//   A value moves toward a simple value as its words move toward zero: an
//   integer toward the value of its range nearest to zero, a magnitude
//   toward fewer bits and then toward zero, a float toward +0 or the value
//   of its range nearest to zero, a list toward fewer elements, an
//   enumerator toward the first one, and a one_of toward its first arm.
//   The word zero gives that simple value.
//
// Shrink
//   The words of a run are its choice sequence.  A fresh run records no
//   word.  When a run fails, the runner takes the words of the run again
//   from Philox, at most kMaxWords of them, into an array on the heap.  It
//   then replays the body on smaller sequences and keeps each one that still
//   fails.  "Smaller" is the shortlex order: fewer words first, and then the
//   lexicographic order of the words.  The passes:
//     elements    removes the words of one element of a list and lowers the
//                 length word of the list to the least word of one element
//                 less, in one edit, so the draws after the list keep their
//                 words.  A replay of the record gives the spans of the
//                 elements, at most kMaxSpans of them
//     remove      removes a block of 8, 4, 2 or 1 words
//     lower       sets one word to the least value that still fails, by a
//                 binary search from zero
//     swap        swaps two adjacent words when the first is larger
//   The lower pass tries zero first.  A replay past the end of the sequence
//   draws the word zero for kMaxWords more words, and then the words of
//   Philox, so a body that draws until a value changes ends.  A failed
//   replay that draws fewer words than the sequence holds cuts the rest.  When the failed run drew more than
//   kMaxWords words, each replay takes the words past kMaxWords from
//   Philox, so the replay is the failed run.  Such a sequence removes no
//   block until a replay draws no word past the record.  A candidate is the
//   sequence with one edit, which a replay reads in place, so a candidate
//   copies no word.  The shrink stops after kShrinkRuns replays.  The body
//   must be deterministic: the same words give the same result.
//
// Report
//   On a failure, the test writes the name, the run and the flags that give
//   the run again to standard error, then the values of the shrunk input,
//   and ends with the site of the call.  An integer is in decimal digits, a
//   float in the shortest text that reads back, a list in brackets, an
//   enumerator by its name, and the arm of a one_of as <index>.  At most
//   detail::kMaxShown values are written.  A body that ends the process,
//   such as by CRUCIBLE_TEST_ASSERT, gets no shrink: it must give false for
//   a failure.
//
// Oracle
//   oracle compares a family operation with its model, often the std form.
//   The test file holds the model inside one opt-out region of the class
//   ORACLE (foundation/Quarantine.h), so the std names stay in the region.
//
// Complexity: the stated count times the scale of runs of the body, and at
// most kShrinkRuns more runs on a failure.  A kept removal moves the later
// words of the failed run one time.

#include <fixy/check/Check.h>
#include <fixy/os/Args.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Convert.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/List.h>
#include <foundation/core/Number.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Philox.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/reflect/EnumName.h>

#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::check {

// The count of the words of one failed run that the shrink keeps: 32 KiB on
// the heap.  A run that draws more takes its later words from Philox in each
// replay.  The budget of the shrink cannot lower many more words than this
// count.
inline constexpr std::size_t kMaxWords = 4096;

// The most replays of the body that one shrink makes.
inline constexpr std::uint32_t kShrinkRuns = 16384;

// The most flags that the plan reads.
inline constexpr std::size_t kMaxPlanFlags = 8;

// The most elements of lists whose spans one replay of the shrink records.
inline constexpr std::size_t kMaxSpans = 1024;

// The count of the runs of a property: a strong count with no arithmetic.
// The scale of the plan multiplies it inside the runner.
class RunCount final {
    std::uint64_t value_ = 0;

public:
    constexpr explicit RunCount(std::uint64_t value) noexcept : value_{value} {}

    [[nodiscard]] constexpr std::uint64_t raw() const noexcept { return value_; }

    [[nodiscard]] friend constexpr bool operator==(RunCount left, RunCount right) noexcept = default;
    [[nodiscard]] friend constexpr std::strong_ordering operator<=>(RunCount left, RunCount right) noexcept = default;
};

class PropertyPlan;
class Draw;
class ChoiceWords;

// The key and the number of one run of a property: the source of the words
// of the run.  The value attests nothing: only the runner gives it to a Draw
// or to the words of a failed run, through their private constructors.
struct RunOrigin {
    std::uint64_t key = 0;
    std::uint64_t run = 0;
};

template <typename Body>
class PropertyRunner;

namespace detail {

// The kind of one value of the report of a failure.
enum class ShownKind : std::uint8_t {
    unsigned_integer,
    signed_integer,
    binary32,
    binary64,
    boolean,
    enumerator,
    list_open,
    list_close,
    alternative
};

// One value that the report replay drew: its kind, its bits, and the name
// of an enumerator.  The padding bytes are a member, so the value has no
// hole.
struct DrawnValue {
    ShownKind kind = ShownKind::unsigned_integer;
    ::foundation::core::FixedArray<std::uint8_t, 7> padding{};
    std::uint64_t bits = 0;
    ::foundation::core::TextView name{};
};

// The most values that the report of a failure writes.
inline constexpr std::size_t kMaxShown = 1024;

// The values of the report replay: the first kMaxShown, and the count of
// the rest.
struct ShownValues {
    ::foundation::core::FixedList<DrawnValue, kMaxShown> values{};
    std::uint64_t more = 0;
};

// The words of one element of a list in a replay: the position of the
// length word of its list, the capacity and the length of the list, and the
// positions from the first word of the element to the word after its last.
struct ElementSpan {
    std::size_t length_position = 0;
    std::size_t capacity = 0;
    std::size_t length = 0;
    std::size_t start = 0;
    std::size_t end = 0;
};

// The spans of the elements of the lists of one replay, in the order in which
// each element ends: an inner element before the element that holds it.
using ElementSpans = ::foundation::core::FixedList<ElementSpan, kMaxSpans>;

// The plan of the flags, or the end of the process with the refused flag.
[[nodiscard]] auto parse_property_flags_(::foundation::core::View<::foundation::core::TextView const> flags) noexcept
    -> PropertyPlan;

// The SipHash-2-4 tag of the name under the fixed public key of the runner,
// as a little-endian word.
[[nodiscard]] std::uint64_t key_of_name_(::foundation::core::TextView name) noexcept;

// Writes the name, the run, the flags of the plan and the values of the
// shrunk input of a failed property, and ends the process with the site of
// the call.
[[noreturn, gnu::cold]] void report_property_failure_(::foundation::core::TextView name, std::uint64_t run,
                                                      PropertyPlan const& plan, ShownValues const& shown,
                                                      ::foundation::core::Site site) noexcept;

// The unsigned word of the bits of a float or a double.
template <::foundation::core::Float T>
using FloatWord = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;

// The count of the values of the enumerators of E: the first index that
// enum_at refuses.  Enumerated holds at least one enumerator.
template <::foundation::core::Enumerated E>
[[nodiscard]] consteval std::size_t enumerator_count_() noexcept {
    std::size_t count = 0;
    while (::foundation::core::enum_at<E>(count).is_some()) {
        ++count;
    }
    return count;
}

}  // namespace detail

// The plan of the runs of one test process (the plan).  Only
// mint_property_plan makes one.  The constructors are user-provided, so the
// plan is not trivially copyable and no implicit-lifetime type: no copy of
// bytes builds a plan that read no flag.
class PropertyPlan final {
public:
    PropertyPlan(PropertyPlan const& other) noexcept : seed_{other.seed_}, scale_{other.scale_} {}
    PropertyPlan& operator=(PropertyPlan const&) = delete("a plan holds the flags of its process");

    // The seed that the key of each property takes.
    [[nodiscard]] std::uint64_t seed() const noexcept { return seed_; }

    // The factor of the count of each property, at least 1.
    [[nodiscard]] std::uint64_t scale() const noexcept { return scale_; }

private:
    friend auto
    detail::parse_property_flags_(::foundation::core::View<::foundation::core::TextView const> flags) noexcept
        -> PropertyPlan;

    PropertyPlan() noexcept {}

    std::uint64_t seed_ = 0;
    std::uint64_t scale_ = 1;
};

// The plan of the flags of a test process (the plan).  Only a context that
// owns the Test capability makes one.
template <TestContext Ctx>
[[nodiscard]] PropertyPlan
mint_property_plan(Ctx const& /*test*/, ::foundation::core::View<::foundation::core::TextView const> flags) noexcept {
    return detail::parse_property_flags_(flags);
}

// The arguments of main after the name of the program, as texts.  An
// argument past kMaxPlanFlags ends the process.  The texts stay valid until
// the process ends (fixy/os/Args.h).
[[nodiscard]] inline ::foundation::core::FixedList<::foundation::core::TextView, kMaxPlanFlags>
read_plan_flags(::fixy::os::Args const& arguments) noexcept {
    ::foundation::core::FixedList<::foundation::core::TextView, kMaxPlanFlags> flags{};
    for (std::size_t position = 1; position < arguments.size(); ++position) {
        ::foundation::core::TextView const flag =
            arguments.get(position).expect("a position below the count holds an argument").view();
        if (flags.append(flag).is_err()) [[unlikely]] {
            ::foundation::core::fatal("property: a test takes at most 8 arguments, and it reads only --seed= and "
                                      "--scale=");
        }
    }
    return flags;
}

// The words of one failed run: the choice sequence of the shrink.  Only the
// runner makes one.  The first count words come from the array.  A word past
// them is zero, or the word of Philox at its position when the failed run
// drew more than kMaxWords words.  A candidate of the shrink is the words
// with one edit: a removed block, a replaced word, or two swapped words.  A
// replay reads the words through the edit, so a candidate copies no word.
class ChoiceWords final {
public:
    ChoiceWords(ChoiceWords const&) = delete("the words of a run have one owner: the runner edits them in place");
    ChoiceWords&
    operator=(ChoiceWords const&) = delete("the words of a run have one owner: the runner edits them in place");

private:
    template <typename Body>
    friend class PropertyRunner;
    friend class Draw;

    // The words past the record.
    enum class Tail : std::uint8_t {
        zero,
        philox
    };

    // The kind of the edit of a candidate.
    enum class EditKind : std::uint8_t {
        none,
        remove,
        replace,
        swap,
        lower_and_remove
    };

    // The edit of a candidate: remove width words from first, replace the
    // word at first with value, swap the words at first and first + 1, or
    // replace the word at lowered with value and remove width words from
    // first, where lowered is below first.
    struct Edit {
        EditKind kind = EditKind::none;
        ::foundation::core::FixedArray<std::uint8_t, 7> padding{};
        std::size_t first = 0;
        std::size_t width = 0;
        std::uint64_t value = 0;
        std::size_t lowered = 0;
    };

    // True when the edit removes a block of words.
    [[nodiscard]] bool removes_words_() const noexcept {
        return edit_.kind == EditKind::remove || edit_.kind == EditKind::lower_and_remove;
    }

    // An array of capacity zero words for the failed run of origin.  The
    // runner fills the words, the count and the tail.
    ChoiceWords(::foundation::effects::Alloc alloc, ::foundation::core::ElementCount capacity,
                RunOrigin origin) noexcept
        : words_{::foundation::core::mint_heap_array_zeroed<std::uint64_t>(
              alloc, ::foundation::core::HeapCount<std::uint64_t>::expect_fits(
                         capacity.raw(), "the words of a failed run are at most kMaxWords"))},
          key_{origin.key},
          run_{origin.run} {}

    // The word of the record at a position below the count, with no edit.
    [[nodiscard]] std::uint64_t stored_(std::size_t position) const noexcept {
        return *words_.get(position).expect("a position below the count is in the array");
    }

    // The count of the words of the candidate: the count less a removed
    // block.
    [[nodiscard]] std::size_t edited_count_() const noexcept {
        return removes_words_() ? count_ - edit_.width : count_;
    }

    // The word at a position of the candidate.
    [[nodiscard]] std::uint64_t word_at_(std::size_t position) const noexcept;

    // Applies the edit to the record, and keeps only the first drawn words
    // when the replay of the candidate drew no word past them.
    void commit_(std::size_t drawn) noexcept {
        if (edit_.kind == EditKind::lower_and_remove) {
            words_.set(edit_.lowered, edit_.value);
        }
        if (removes_words_()) {
            for (std::size_t position = edit_.first; position + edit_.width < count_; ++position) {
                words_.set(position, stored_(position + edit_.width));
            }
            count_ -= edit_.width;
        } else if (edit_.kind == EditKind::replace) {
            words_.set(edit_.first, edit_.value);
        } else if (edit_.kind == EditKind::swap) {
            std::uint64_t const first = stored_(edit_.first);
            words_.set(edit_.first, stored_(edit_.first + 1));
            words_.set(edit_.first + 1, first);
        }
        edit_ = Edit{};
        if (drawn <= count_) {
            count_ = drawn;
            tail_ = Tail::zero;
        }
    }

    ::foundation::core::HeapArray<std::uint64_t, ::foundation::core::WithHolder> words_;
    std::size_t count_ = 0;
    std::uint64_t key_ = 0;
    std::uint64_t run_ = 0;
    Edit edit_{};
    Tail tail_ = Tail::zero;
    ::foundation::core::FixedArray<std::uint8_t, 7> padding_{};
};

// The source of the inputs of one run of a property (the draws).
class Draw {
public:
    // A word of 64 bits.
    [[nodiscard]] std::uint64_t word() noexcept {
        std::uint64_t const value = next_word_();
        show_(detail::ShownKind::unsigned_integer, value);
        return value;
    }

    // A value from low to high, both included (the draws).  The origin is
    // the value of the range nearest to zero.  When the range holds values
    // on the two sides of the origin, a first word picks the side: a word
    // below 2^63 picks the side above the origin.  The next word gives the
    // distance from the origin, which grows with the word, so the word zero
    // gives the origin.
    template <std::integral T>
        requires(!std::same_as<T, bool>)
    [[nodiscard]] T integer(T low, T high) noexcept {
        if (low > high) [[unlikely]] {
            ::foundation::core::fatal("Draw::integer got a low bound above its high bound");
        }
        std::uint64_t const origin = origin_bits_(low, high);
        std::uint64_t const up = bits_of_(high) - origin;
        std::uint64_t const down = origin - bits_of_(low);
        bool is_down = up == 0 && down != 0;
        if (up != 0 && down != 0) {
            is_down = (next_word_() >> 63) != 0;
        }
        std::uint64_t const distance = scale_(next_word_(), is_down ? down : up);
        T const value = value_of_bits_<T>(is_down ? origin - distance : origin + distance);
        show_(std::is_signed_v<T> ? detail::ShownKind::signed_integer : detail::ShownKind::unsigned_integer,
              bits_of_(value));
        return value;
    }

    // An integer of T of each magnitude (the draws), so a small value is as
    // frequent as a large one.  A hidden first word picks a count of bits
    // from 0 to the width of T.  The value is an integer of that count of
    // bits, as in integer: from 0 to 2^count - 1 for an unsigned T, and from
    // -2^(count - 1) to 2^(count - 1) - 1 for a signed T.  The count is the
    // first word, so the shrink lowers it first, and the report shows only
    // the value.  The word zero gives 0.
    template <std::integral T>
        requires(!std::same_as<T, bool>)
    [[nodiscard]] T magnitude() noexcept {
        constexpr std::uint64_t width = ::foundation::core::bits_of<T>;
        ++hidden_depth_;
        std::uint64_t const count = integer<std::uint64_t>(0, width);
        --hidden_depth_;
        // The bits of the bounds, in two's complement for a negative bound.
        std::uint64_t low = 0;
        std::uint64_t high = 0;
        if (count != 0) {
            if constexpr (std::is_signed_v<T>) {
                std::uint64_t const half = std::uint64_t{1} << (count - 1);
                low = std::uint64_t{0} - half;
                high = half - 1;
            } else {
                high = ~std::uint64_t{0} >> (64 - count);
            }
        }
        return integer<T>(value_of_bits_<T>(low), value_of_bits_<T>(high));
    }

    // A bool, false for the word zero.
    [[nodiscard]] bool boolean() noexcept {
        ++hidden_depth_;
        bool const value = integer<std::uint8_t>(0, 1) == 1;
        --hidden_depth_;
        show_(detail::ShownKind::boolean, value ? 1U : 0U);
        return value;
    }

    // Each value of T (the draws).  A first word below 2^63 gives a general
    // value: a side word as in integer, and a distance from zero over the
    // bit patterns of the finite values, so the word zero gives +0.  A first
    // word at or above 2^63 gives one of the 16 edge values, in this order:
    // +0, -0, +1, -1, the smallest and the largest subnormal, the smallest
    // normal and the largest finite value, each with its two signs, +inf,
    // -inf, the quiet NaN, and the signaling NaN with the sign bit and the
    // payload 1.  Each edge value comes in about one draw of 32.
    template <::foundation::core::Float T>
    [[nodiscard]] T floating() noexcept {
        using Word = detail::FloatWord<T>;
        ++hidden_depth_;
        std::uint64_t const selector = next_word_();
        Word bits = 0;
        if (selector < kHalfWord) {
            bool const is_negative = (next_word_() >> 63) != 0;
            auto const magnitude = static_cast<Word>(scale_(next_word_(), float_bits_(::foundation::core::max_of<T>)));
            bits = is_negative ? static_cast<Word>(magnitude | sign_mask_<T>()) : magnitude;
        } else {
            bits = edge_bits_<T>(scale_((selector - kHalfWord) << 1, kFloatEdges - 1));
        }
        --hidden_depth_;
        T const value = __builtin_bit_cast(T, bits);
        show_float_(value);
        return value;
    }

    // A value of the range (the draws).  The order is the order of the
    // values, with -0 below +0.  The origin is the value of the range
    // nearest to zero, +0 when the range holds it.  A first word below 2^63
    // gives a side word as in integer, and a distance from the origin that
    // counts bit patterns, so the word zero gives the origin.  A first word
    // at or above 2^63 gives one of 8 edge values: the origin, the low
    // bound, the high bound, -0, the smallest subnormal with each sign, +1
    // and -1.  An edge value outside the range gives the origin.  A range
    // can hold an infinity.  Bounds holds no NaN.
    template <::foundation::core::Float T>
    [[nodiscard]] T floating(::foundation::core::Bounds<T> range) noexcept {
        using Word = detail::FloatWord<T>;
        Word const low_key = ordered_key_<T>(float_bits_(range.lo()));
        Word const high_key = ordered_key_<T>(float_bits_(range.hi()));
        Word const zero_key = sign_mask_<T>();
        Word origin = zero_key;
        if (low_key >= zero_key) {
            origin = low_key;
        } else if (high_key < zero_key) {
            origin = high_key;
        }
        ++hidden_depth_;
        std::uint64_t const selector = next_word_();
        Word key = origin;
        if (selector < kHalfWord) {
            std::uint64_t const up = high_key - origin;
            std::uint64_t const down = origin - low_key;
            bool is_down = up == 0 && down != 0;
            if (up != 0 && down != 0) {
                is_down = (next_word_() >> 63) != 0;
            }
            auto const distance = static_cast<Word>(scale_(next_word_(), is_down ? down : up));
            key = is_down ? static_cast<Word>(origin - distance) : static_cast<Word>(origin + distance);
        } else {
            std::uint64_t const edge = scale_((selector - kHalfWord) << 1, kRangeEdges - 1);
            Word const candidate = range_edge_key_<T>(edge, origin, low_key, high_key);
            key = candidate >= low_key && candidate <= high_key ? candidate : origin;
        }
        --hidden_depth_;
        T const value = __builtin_bit_cast(T, bits_of_ordered_key_<T>(key));
        show_float_(value);
        return value;
    }

    // A list of 0 to Capacity elements (the draws): a length word as in
    // integer, then each element from element.  The list moves toward fewer
    // elements as the length word moves toward zero.
    template <std::size_t Capacity, typename Element>
        requires ::foundation::core::IndexCount<Capacity> && ::foundation::linear::LentNothrowCall<Element&, Draw&>
              && ::foundation::linear::HoldsNoLinearValue<Element>
    [[nodiscard]] ::foundation::core::FixedList<::foundation::linear::lent_result_t<Element&, Draw&>, Capacity>
    list(Element&& element) noexcept {
        std::size_t const length_position = position_;
        ++hidden_depth_;
        std::size_t const length = integer<std::size_t>(0, Capacity);
        --hidden_depth_;
        show_(detail::ShownKind::list_open, 0);
        ::foundation::core::FixedList<::foundation::linear::lent_result_t<Element&, Draw&>, Capacity> items{};
        for (std::size_t index = 0; index < length; ++index) {
            std::size_t const start = position_;
            static_cast<void>(items.append(::foundation::linear::call_lent(element, *this))
                                  .expect("the length of a list is at most its capacity"));
            record_span_(detail::ElementSpan{.length_position = length_position,
                                             .capacity = Capacity,
                                             .length = length,
                                             .start = start,
                                             .end = position_});
        }
        show_(detail::ShownKind::list_close, 0);
        return items;
    }

    // One enumerator of E, by its index in the ascending order of the values
    // of the enumerators (enum_at of foundation/core/Scalar.h), so a hole in
    // the values draws no value that names no enumerator.  The word zero
    // gives the enumerator with the lowest value.
    template <::foundation::core::Enumerated E>
    [[nodiscard]] E enumerator() noexcept {
        ++hidden_depth_;
        std::size_t const index = integer<std::size_t>(0, detail::enumerator_count_<E>() - 1);
        --hidden_depth_;
        E const value = ::foundation::core::enum_at<E>(index).expect("an index below the count names an enumerator");
        if constexpr (::foundation::reflect::ScopedEnum<E>) {
            show_named_(::foundation::core::enum_name_text(value));
        } else if constexpr (std::is_signed_v<std::underlying_type_t<E>>) {
            show_(detail::ShownKind::signed_integer,
                  static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::underlying_type_t<E>>(value))));
        } else {
            show_(detail::ShownKind::unsigned_integer,
                  static_cast<std::uint64_t>(static_cast<std::underlying_type_t<E>>(value)));
        }
        return value;
    }

    // The value of one arm, as a OneOf of the results of the arms (the
    // draws).  An index word picks the arm, and the word zero picks the
    // first arm.  The gate of OneOf refuses two arms of one result type.
    template <typename... Arms>
        requires(sizeof...(Arms) >= 2) && (::foundation::linear::LentNothrowCall<Arms&, Draw&> && ...)
             && (::foundation::linear::HoldsNoLinearValue<Arms> && ...)
    [[nodiscard]] ::foundation::core::OneOf<::foundation::linear::lent_result_t<Arms&, Draw&>...>
    one_of(Arms&&... arms) noexcept {
        ++hidden_depth_;
        std::size_t const index = integer<std::size_t>(0, sizeof...(Arms) - 1);
        --hidden_depth_;
        show_(detail::ShownKind::alternative, index);
        return call_arm_<::foundation::core::OneOf<::foundation::linear::lent_result_t<Arms&, Draw&>...>, 0>(index,
                                                                                                             arms...);
    }

    // The source of the words of run RUN of the key SEED (the key and
    // words).  A test can also draw values outside a property with it.
    Draw(std::uint64_t seed, std::uint32_t run) noexcept : key_{seed}, run_{run} {}

    Draw(Draw const&) = delete("a Draw is the source of one run, and a copy would give its words two times");
    Draw& operator=(Draw const&) = delete("a Draw is the source of one run, and a copy would give its words two times");

private:
    template <typename Body>
    friend class PropertyRunner;
    friend class ChoiceWords;

    // The half of the range of a word: a first word below it gives a general
    // value, and a first word at or above it gives an edge value.
    static constexpr std::uint64_t kHalfWord = std::uint64_t{1} << 63;
    static constexpr std::uint64_t kFloatEdges = 16;
    static constexpr std::uint64_t kRangeEdges = 8;
    static constexpr std::uint64_t kNoBlock = ~std::uint64_t{0};

    explicit Draw(RunOrigin fresh) noexcept : key_{fresh.key}, run_{fresh.run} {}

    explicit Draw(ChoiceWords const& replay) noexcept : key_{replay.key_}, run_{replay.run_}, replay_{&replay} {}

    Draw(ChoiceWords const& replay, detail::ShownValues& shown) noexcept
        : key_{replay.key_}, run_{replay.run_}, replay_{&replay}, shown_{&shown} {}

    Draw(ChoiceWords const& replay, detail::ElementSpans& spans) noexcept
        : key_{replay.key_}, run_{replay.run_}, replay_{&replay}, spans_{&spans} {}

    // The bits of an integer of at most 64 bits, which wrap: a negative value
    // gives its bits of two's complement.
    template <typename T>
    [[nodiscard]] static std::uint64_t bits_of_(T value) noexcept {
        if constexpr (std::same_as<T, std::uint64_t>) {
            return value;
        } else {
            return static_cast<std::uint64_t>(value);
        }
    }

    // The integer of the low bits, the inverse of bits_of_ for each value of T.
    template <typename T>
    [[nodiscard]] static T value_of_bits_(std::uint64_t bits) noexcept {
        if constexpr (std::same_as<T, std::uint64_t>) {
            return bits;
        } else {
            return static_cast<T>(bits);
        }
    }

    // The bits of the value of the range nearest to zero: zero when the
    // range holds it, and else the bound nearer to it.
    template <typename T>
    [[nodiscard]] static std::uint64_t origin_bits_(T low, T high) noexcept {
        if (low > T{0}) return bits_of_(low);
        if (high < T{0}) return bits_of_(high);
        return 0;
    }

    // The word scaled onto the distances from zero to longest, both
    // included: the high 64 bits of word * (longest + 1).  The scale keeps
    // the order of the words, so a smaller word gives a distance that is not
    // larger, and each distance has a word.
    [[nodiscard]] static std::uint64_t scale_(std::uint64_t word, std::uint64_t longest) noexcept {
        if (longest == ~std::uint64_t{0}) return word;
        std::uint64_t const factor = longest + 1;
        constexpr std::uint64_t half_mask = 0xFFFFFFFFu;
        std::uint64_t const word_high = word >> 32;
        std::uint64_t const word_low = word & half_mask;
        std::uint64_t const factor_high = factor >> 32;
        std::uint64_t const factor_low = factor & half_mask;
        std::uint64_t const low_low = word_low * factor_low;
        std::uint64_t const low_high = word_low * factor_high;
        std::uint64_t const high_low = word_high * factor_low;
        std::uint64_t const high_high = word_high * factor_high;
        std::uint64_t const middle = (low_low >> 32) + (low_high & half_mask) + (high_low & half_mask);
        return high_high + (low_high >> 32) + (high_low >> 32) + (middle >> 32);
    }

    // The bits of a float or a double.
    template <::foundation::core::Float T>
    [[nodiscard]] static detail::FloatWord<T> float_bits_(T value) noexcept {
        return __builtin_bit_cast(detail::FloatWord<T>, value);
    }

    // The sign bit of a float or a double.
    template <::foundation::core::Float T>
    [[nodiscard]] static constexpr detail::FloatWord<T> sign_mask_() noexcept {
        return static_cast<detail::FloatWord<T>>(detail::FloatWord<T>{1} << (::foundation::core::bits_of<T> - 1));
    }

    // The key of the bits in the order of the values: a negative value
    // gives the complement of its bits, and a positive value sets the sign
    // bit.  So -0 is one below +0, and the keys of the infinities are the
    // ends of the order of the values that are no NaN.
    template <::foundation::core::Float T>
    [[nodiscard]] static detail::FloatWord<T> ordered_key_(detail::FloatWord<T> bits) noexcept {
        if ((bits & sign_mask_<T>()) != 0) {
            return static_cast<detail::FloatWord<T>>(~bits);
        }
        return static_cast<detail::FloatWord<T>>(bits | sign_mask_<T>());
    }

    // The bits of a key of ordered_key_, its inverse.
    template <::foundation::core::Float T>
    [[nodiscard]] static detail::FloatWord<T> bits_of_ordered_key_(detail::FloatWord<T> key) noexcept {
        if ((key & sign_mask_<T>()) != 0) {
            return static_cast<detail::FloatWord<T>>(key & static_cast<detail::FloatWord<T>>(~sign_mask_<T>()));
        }
        return static_cast<detail::FloatWord<T>>(~key);
    }

    // The bits of edge value INDEX of floating<T>(), in the order of its
    // comment.
    template <::foundation::core::Float T>
    [[nodiscard]] static detail::FloatWord<T> edge_bits_(std::uint64_t index) noexcept {
        using Word = detail::FloatWord<T>;
        Word const sign = sign_mask_<T>();
        Word const one = float_bits_(T{1});
        Word const smallest_subnormal = float_bits_(::foundation::core::min_subnormal_of<T>);
        Word const smallest_normal = float_bits_(::foundation::core::min_normal_of<T>);
        Word const largest_subnormal = static_cast<Word>(smallest_normal - 1);
        Word const largest_finite = float_bits_(::foundation::core::max_of<T>);
        Word const infinity = float_bits_(::foundation::core::infinity_of<T>);
        Word const quiet_nan = float_bits_(::foundation::core::quiet_nan_of<T>);
        Word magnitude = 0;
        switch (index / 2) {
            case 0:
                magnitude = 0;
                break;
            case 1:
                magnitude = one;
                break;
            case 2:
                magnitude = smallest_subnormal;
                break;
            case 3:
                magnitude = largest_subnormal;
                break;
            case 4:
                magnitude = smallest_normal;
                break;
            case 5:
                magnitude = largest_finite;
                break;
            case 6:
                magnitude = infinity;
                break;
            default:
                return index % 2 == 0 ? quiet_nan : static_cast<Word>(sign | infinity | Word{1});
        }
        return index % 2 == 0 ? magnitude : static_cast<Word>(magnitude | sign);
    }

    // The key of edge value INDEX of floating(range), in the order of its
    // comment.
    template <::foundation::core::Float T>
    [[nodiscard]] static detail::FloatWord<T> range_edge_key_(std::uint64_t index, detail::FloatWord<T> origin,
                                                              detail::FloatWord<T> low_key,
                                                              detail::FloatWord<T> high_key) noexcept {
        using Word = detail::FloatWord<T>;
        Word const sign = sign_mask_<T>();
        Word const smallest_subnormal = float_bits_(::foundation::core::min_subnormal_of<T>);
        Word const one = float_bits_(T{1});
        switch (index) {
            case 0:
                return origin;
            case 1:
                return low_key;
            case 2:
                return high_key;
            case 3:
                return ordered_key_<T>(sign);
            case 4:
                return ordered_key_<T>(smallest_subnormal);
            case 5:
                return ordered_key_<T>(static_cast<Word>(smallest_subnormal | sign));
            case 6:
                return ordered_key_<T>(one);
            default:
                return ordered_key_<T>(static_cast<Word>(one | sign));
        }
    }

    // The arm of index CHOSEN, from the arm at POSITION on.
    template <typename Result, std::size_t Position, typename First, typename... Rest>
    [[nodiscard]] Result call_arm_(std::size_t chosen, First& first, Rest&... rest) noexcept {
        if constexpr (sizeof...(Rest) == 0) {
            return Result{::foundation::linear::call_lent(first, *this)};
        } else {
            if (chosen == Position) {
                return Result{::foundation::linear::call_lent(first, *this)};
            }
            return call_arm_<Result, Position + 1>(chosen, rest...);
        }
    }

    // Word POSITION of the run: half of block POSITION / 2 of the key and
    // the run.  A Draw keeps the last block, so two words of one block take
    // one block of Philox.
    [[nodiscard]] static ::foundation::core::Philox4x32::Counter philox_block_(std::uint64_t key, std::uint64_t run,
                                                                               std::uint64_t block) noexcept {
        using ::foundation::core::Philox4x32;
        using ::foundation::core::wrapping_narrow;
        return Philox4x32::generate(
            Philox4x32::Counter{wrapping_narrow<std::uint32_t>(block), wrapping_narrow<std::uint32_t>(block >> 32),
                                wrapping_narrow<std::uint32_t>(run), wrapping_narrow<std::uint32_t>(run >> 32)},
            Philox4x32::Key{wrapping_narrow<std::uint32_t>(key), wrapping_narrow<std::uint32_t>(key >> 32)});
    }

    // The word of one half of a block.
    [[nodiscard]] static std::uint64_t word_of_block_(::foundation::core::Philox4x32::Counter const& block,
                                                      std::size_t position) noexcept {
        using ::foundation::core::index;
        bool const is_first_half = position % 2 == 0;
        std::uint64_t const high = is_first_half ? block.at(index<0>()) : block.at(index<2>());
        std::uint64_t const low = is_first_half ? block.at(index<1>()) : block.at(index<3>());
        return (high << 32) | low;
    }

    [[nodiscard]] std::uint64_t next_word_() noexcept {
        std::uint64_t value = 0;
        if (replay_ != nullptr) {
            value = replay_->word_at_(position_);
        } else {
            std::uint64_t const block = position_ / 2;
            if (block != cached_block_number_) {
                cached_block_ = philox_block_(key_, run_, block);
                cached_block_number_ = block;
            }
            value = word_of_block_(cached_block_, position_);
        }
        ++position_;
        return value;
    }

    void show_(detail::ShownKind kind, std::uint64_t bits) noexcept {
        if (shown_ == nullptr || hidden_depth_ != 0) [[likely]] {
            return;
        }
        push_shown_(detail::DrawnValue{kind, {}, bits, {}});
    }

    void show_named_(::foundation::core::TextView name) noexcept {
        if (shown_ == nullptr || hidden_depth_ != 0) [[likely]] {
            return;
        }
        push_shown_(detail::DrawnValue{detail::ShownKind::enumerator, {}, 0, name});
    }

    template <::foundation::core::Float T>
    void show_float_(T value) noexcept {
        if constexpr (sizeof(T) == 4) {
            show_(detail::ShownKind::binary32, float_bits_(value));
        } else {
            show_(detail::ShownKind::binary64, float_bits_(value));
        }
    }

    void push_shown_(detail::DrawnValue const& value) noexcept {
        if (shown_->values.append(value).is_err()) {
            ++shown_->more;
        }
    }

    // Records the span of one element of a list in the replay of the spans.
    // A span past kMaxSpans has no record.
    void record_span_(detail::ElementSpan const& span) noexcept {
        if (spans_ == nullptr) [[likely]] {
            return;
        }
        static_cast<void>(spans_->append(span));
    }

    std::uint64_t key_ = 0;
    std::uint64_t run_ = 0;
    std::size_t position_ = 0;
    // The words of a replay, or no words for a fresh run.
    ChoiceWords const* replay_ = nullptr;
    // The values of the report replay, or none outside it.
    detail::ShownValues* shown_ = nullptr;
    // The spans of the elements of the lists in the replay of the spans, or
    // none outside it.
    detail::ElementSpans* spans_ = nullptr;
    // The depth of the draws inside a draw, whose values the report does not
    // write: the length of a list, the index of an enumerator.
    std::uint64_t hidden_depth_ = 0;
    std::uint64_t cached_block_number_ = kNoBlock;
    ::foundation::core::Philox4x32::Counter cached_block_{};
    // GCC counts a class whose copies are all deleted as trivially copyable,
    // so a copy of bytes could make a Draw in the replay state.  The seal
    // closes that route (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

inline std::uint64_t ChoiceWords::word_at_(std::size_t position) const noexcept {
    std::size_t const source = removes_words_() && position >= edit_.first ? position + edit_.width : position;
    if (source < count_) {
        if (edit_.kind == EditKind::replace && source == edit_.first) {
            return edit_.value;
        }
        if (edit_.kind == EditKind::lower_and_remove && source == edit_.lowered) {
            return edit_.value;
        }
        if (edit_.kind == EditKind::swap && source == edit_.first) {
            return stored_(source + 1);
        }
        if (edit_.kind == EditKind::swap && source == edit_.first + 1) {
            return stored_(edit_.first);
        }
        return stored_(source);
    }
    // The zeros past the record end after kMaxWords words.  A body that draws
    // until a value changes, such as a draw of a second key that must differ
    // from the first, then gets the words of Philox and ends, as its fresh
    // run did.
    if (tail_ == Tail::zero && source - count_ < kMaxWords) {
        return 0;
    }
    return Draw::word_of_block_(Draw::philox_block_(key_, run_, position / 2), position);
}

// A body of a property: it takes a Draw, gives true when the property holds,
// and does not throw.
template <typename Body>
concept PropertyBody = ::foundation::linear::LentNothrowCallTo<bool, Body&, Draw&>;

// A context that runs a property: it owns the Test capability, and the
// Alloc capability for the words of a failed run.
template <typename Ctx>
concept PropertyContext = TestContext<Ctx> && eff::CtxOwnsCapability<Ctx, eff::Effect::Alloc>;

// The runs and the shrink of one property (the shrink).
template <typename Body>
class PropertyRunner final {
public:
    // Runs body on runs 0 to runs - 1 of the key.  On the first run that
    // fails, the shrink finds a smaller input, and the test ends with the
    // report of the shrunk input.
    static void run_all(::foundation::effects::Alloc alloc, Body& body, std::uint64_t key, RunCount runs,
                        ::foundation::core::TextView name, PropertyPlan const& plan,
                        ::foundation::core::Site site) noexcept {
        for (std::uint64_t run = 0; run < runs.raw(); ++run) {
            Draw draw{RunOrigin{.key = key, .run = run}};
            if (::foundation::linear::call_lent(body, draw)) [[likely]] {
                continue;
            }
            fail_(alloc, body, RunOrigin{.key = key, .run = run}, draw.position_, name, plan, site);
        }
    }

private:
    PropertyRunner(Body& body, ChoiceWords& failed) noexcept : body_{&body}, failed_{&failed} {}

    // Takes the words of the failed run from Philox, shrinks them, and ends
    // the process with the report.
    [[noreturn, gnu::cold, gnu::noinline]] static void
    fail_(::foundation::effects::Alloc alloc, Body& body, RunOrigin origin, std::size_t drawn,
          ::foundation::core::TextView name, PropertyPlan const& plan, ::foundation::core::Site site) noexcept {
        bool const is_capped = drawn > kMaxWords;
        std::size_t const recorded = is_capped ? kMaxWords : drawn;
        ChoiceWords failed{alloc, ::foundation::core::ElementCount{recorded}, origin};
        for (std::size_t position = 0; position < recorded; ++position) {
            failed.words_.set(
                position, Draw::word_of_block_(Draw::philox_block_(origin.key, origin.run, position / 2), position));
        }
        failed.count_ = recorded;
        failed.tail_ = is_capped ? ChoiceWords::Tail::philox : ChoiceWords::Tail::zero;
        PropertyRunner runner{body, failed};
        runner.shrink_();
        runner.report_(name, origin.run, plan, site);
    }

    // True when the body fails on the words with the edit.  A failure keeps
    // the edit, and else the words stay as they were.  Each call is one run
    // of the budget.
    [[nodiscard]] bool try_edit_(ChoiceWords::Edit const& edit) noexcept {
        --budget_;
        failed_->edit_ = edit;
        Draw draw{*failed_};
        bool const is_failed = !::foundation::linear::call_lent(*body_, draw);
        if (is_failed) {
            failed_->commit_(draw.position_);
        } else {
            failed_->edit_ = ChoiceWords::Edit{};
        }
        return is_failed;
    }

    // Each pass until no pass gives a smaller sequence, or until the budget
    // ends.
    void shrink_() noexcept {
        bool has_improved = true;
        while (has_improved && budget_ > 0) {
            has_improved = false;
            if (failed_->tail_ == ChoiceWords::Tail::zero && remove_elements_()) {
                has_improved = true;
            }
            if (failed_->tail_ == ChoiceWords::Tail::zero && remove_blocks_()) {
                has_improved = true;
            }
            if (lower_words_()) {
                has_improved = true;
            }
            if (swap_words_()) {
                has_improved = true;
            }
        }
    }

    // Removes each element of a list that the failure does not need, from the
    // last element that a replay of the record shows.  One edit removes the
    // words of the element and lowers the length word of its list to the
    // least word of one element less, so the draws after the list read the
    // words that they read before.  A kept edit moves the later spans, so the
    // pass replays the record again after it.  Each replay is one run of the
    // budget.
    [[nodiscard]] bool remove_elements_() noexcept {
        bool has_improved = false;
        bool has_removed = true;
        while (has_removed && budget_ > 0) {
            has_removed = false;
            detail::ElementSpans spans{};
            --budget_;
            {
                Draw draw{*failed_, spans};
                static_cast<void>(::foundation::linear::call_lent(*body_, draw));
            }
            for (std::size_t index = spans.size(); index-- > 0 && budget_ > 0;) {
                detail::ElementSpan const span = *spans.get(index).expect("an index below the size holds a span");
                if (span.end > failed_->count_) {
                    continue;
                }
                if (try_edit_(ChoiceWords::Edit{.kind = ChoiceWords::EditKind::lower_and_remove,
                                                .padding = {},
                                                .first = span.start,
                                                .width = span.end - span.start,
                                                .value = least_word_of_(span.length - 1, span.capacity),
                                                .lowered = span.length_position})) {
                    has_improved = true;
                    has_removed = true;
                    break;
                }
            }
        }
        return has_improved;
    }

    // The least word that the length draw of a list of the capacity reads as
    // the length, by a binary search over the scale of Draw::integer, which
    // keeps the order of the words.  Complexity: 64 steps of the scale.
    [[nodiscard]] static std::uint64_t least_word_of_(std::size_t length, std::size_t capacity) noexcept {
        std::uint64_t low = 0;
        std::uint64_t high = ~std::uint64_t{0};
        while (low < high) {
            std::uint64_t const middle = low + (high - low) / 2;
            if (Draw::scale_(middle, capacity) >= length) {
                high = middle;
            } else {
                low = middle + 1;
            }
        }
        return low;
    }

    // Removes each block of 8, 4, 2 and 1 words that the failure does not
    // need, from the last block.  A record with a tail of Philox removes no
    // word, because a removal would move the tail.
    [[nodiscard]] bool remove_blocks_() noexcept {
        constexpr ::foundation::core::FixedArray<std::size_t, 4> widths{8, 4, 2, 1};
        bool has_improved = false;
        for (std::size_t const width : widths) {
            for (std::size_t start = failed_->count_; start-- > 0 && budget_ > 0;) {
                if (failed_->tail_ != ChoiceWords::Tail::zero || start + width > failed_->count_) {
                    continue;
                }
                if (try_edit_(ChoiceWords::Edit{.kind = ChoiceWords::EditKind::remove,
                                                .padding = {},
                                                .first = start,
                                                .width = width,
                                                .value = 0,
                                                .lowered = 0})) {
                    has_improved = true;
                }
            }
        }
        return has_improved;
    }

    // Sets each word to the least value that still fails: zero first, and
    // else a binary search from one.  The search reads a failure that is not
    // monotone in the word as the least failure that it finds.
    [[nodiscard]] bool lower_words_() noexcept {
        bool has_improved = false;
        for (std::size_t position = 0; position < failed_->count_ && budget_ > 0; ++position) {
            std::uint64_t const current = failed_->stored_(position);
            if (current == 0) {
                continue;
            }
            if (try_edit_(replace_(position, 0))) {
                has_improved = true;
                continue;
            }
            std::uint64_t low = 1;
            std::uint64_t high = current;
            while (low < high && budget_ > 0 && position < failed_->count_) {
                std::uint64_t const middle = low + (high - low) / 2;
                if (try_edit_(replace_(position, middle))) {
                    high = middle;
                    has_improved = true;
                } else {
                    low = middle + 1;
                }
            }
        }
        return has_improved;
    }

    // Swaps each two adjacent words whose first word is larger, when the
    // failure stays.
    [[nodiscard]] bool swap_words_() noexcept {
        bool has_improved = false;
        for (std::size_t position = 0; position + 1 < failed_->count_ && budget_ > 0; ++position) {
            if (failed_->stored_(position) <= failed_->stored_(position + 1)) {
                continue;
            }
            if (try_edit_(ChoiceWords::Edit{.kind = ChoiceWords::EditKind::swap,
                                            .padding = {},
                                            .first = position,
                                            .width = 0,
                                            .value = 0,
                                            .lowered = 0})) {
                has_improved = true;
            }
        }
        return has_improved;
    }

    // The edit that replaces the word at a position.
    [[nodiscard]] static ChoiceWords::Edit replace_(std::size_t position, std::uint64_t value) noexcept {
        return ChoiceWords::Edit{.kind = ChoiceWords::EditKind::replace,
                                 .padding = {},
                                 .first = position,
                                 .width = 0,
                                 .value = value,
                                 .lowered = 0};
    }

    // Runs the body one more time on the shrunk words, and ends the process
    // with the report of the values that it drew.
    [[noreturn]] void report_(::foundation::core::TextView name, std::uint64_t run, PropertyPlan const& plan,
                              ::foundation::core::Site site) noexcept {
        detail::ShownValues shown{};
        Draw draw{*failed_, shown};
        static_cast<void>(::foundation::linear::call_lent(*body_, draw));
        detail::report_property_failure_(name, run, plan, shown, site);
    }

    Body* body_;
    ChoiceWords* failed_;
    std::uint32_t budget_ = kShrinkRuns;
};

namespace detail {

// The runs of body for property and for oracle, whose gates read the bodies of the
// caller.
template <PropertyContext Ctx, typename Body>
void run_property_(Ctx const& test, PropertyPlan const& plan, ::foundation::core::TextView name, RunCount count,
                   Body& body, ::foundation::core::Site site) noexcept {
    ::foundation::linear::lend_kept(body);
    std::uint64_t const key = key_of_name_(name) ^ plan.seed();
    RunCount const runs{::foundation::core::saturating_mul<std::uint64_t>(count.raw(), plan.scale())};
    PropertyRunner<Body>::run_all(eff::extract_bare_from_ctx<eff::Effect::Alloc>(test), body, key, runs, name, plan,
                                  site);
}

}  // namespace detail

// Runs body on the stated count of runs, times the scale of the plan, of the
// property NAME (the plan, the key and words).  On the first run that fails,
// the shrink finds a smaller input, and the test ends with the report of the
// shrunk input and the site of the call.  The door calls the body for each
// run with no consume, so the body holds no linear value by value.  Each run has
// a Draw of its own, so the body stores no borrow of it outside its call and keeps
// none for its next run (RepeatGates of foundation/core/DoorGates.h).
template <PropertyContext Ctx, typename Body>
    requires PropertyBody<Body> && ::foundation::core::RepeatGates<Body, Draw&>
void property(Ctx const& test, PropertyPlan const& plan, ::foundation::core::TextView name, RunCount count, Body&& body,
              ::foundation::core::Site site = ::foundation::core::Site{}) noexcept {
    ::foundation::core::repeat_body_t<Body, Draw&>& take_draw = body;
    detail::run_property_(test, plan, name, count, take_draw, site);
}

// A body that can store a borrow of its Draw outside its call binds to this overload,
// so the refusal gives its reason.
template <PropertyContext Ctx, typename Body>
    requires PropertyBody<Body> && ::foundation::core::StoringRepeatBody<Body, Draw&>
void property(Ctx const& test, PropertyPlan const& plan, ::foundation::core::TextView name, RunCount count, Body&& body,
              ::foundation::core::Site site = ::foundation::core::Site{}) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).  The
// overload tests no call, as the twin of call_lent does: PropertyBody refuses
// a linear body.
template <PropertyContext Ctx, typename Body>
    requires ::foundation::core::LinearBody<Body>
void property(Ctx const& test, PropertyPlan const& plan, ::foundation::core::TextView name, RunCount count, Body&& body,
              ::foundation::core::Site site = ::foundation::core::Site{}) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// The input of one run of an oracle, as the family and the model get it.
template <typename Generate>
using oracle_input_t = ::foundation::linear::lent_result_t<Generate&, Draw&> const&;

// The three bodies of an oracle: generate draws an input, and family and model give
// results of it that compare.  None throws.
template <typename Generate, typename Family, typename Model>
concept OracleBodies =
    ::foundation::linear::LentNothrowCall<Generate&, Draw&>
    && ::foundation::linear::LentNothrowCall<Family&, oracle_input_t<Generate>>
    && ::foundation::linear::LentNothrowCall<Model&, oracle_input_t<Generate>>
    && std::equality_comparable_with<::foundation::linear::lent_result_t<Family&, oracle_input_t<Generate>>,
                                     ::foundation::linear::lent_result_t<Model&, oracle_input_t<Generate>>>;

// The property that family and model give the same result for each input
// that generate draws (the oracle).  The door calls the three for each run
// with no consume, so none holds a linear value by value.  The Draw and the input
// end with their run, so none of the three keeps a borrow of them, as for property.
template <PropertyContext Ctx, typename Generate, typename Family, typename Model>
    requires OracleBodies<Generate, Family, Model> && ::foundation::core::RepeatGates<Generate, Draw&>
          && ::foundation::core::RepeatGates<Family, oracle_input_t<Generate>>
          && ::foundation::core::RepeatGates<Model, oracle_input_t<Generate>>
void oracle(Ctx const& test, PropertyPlan const& plan, ::foundation::core::TextView name, RunCount count,
            Generate&& generate, Family&& family, Model&& model,
            ::foundation::core::Site site = ::foundation::core::Site{}) noexcept {
    ::foundation::core::repeat_body_t<Generate, Draw&>& take_draw = generate;
    ::foundation::core::repeat_body_t<Family, oracle_input_t<Generate>>& run_family = family;
    ::foundation::core::repeat_body_t<Model, oracle_input_t<Generate>>& run_model = model;
    auto const compare = [&take_draw, &run_family, &run_model](Draw& draw) noexcept -> bool {
        auto const input = ::foundation::linear::call_lent(take_draw, draw);
        return ::foundation::linear::call_lent(run_family, input) == ::foundation::linear::call_lent(run_model, input);
    };
    detail::run_property_(test, plan, name, count, compare, site);
}

// A generate, a family or a model that can store a borrow of its argument outside its
// call binds to this overload, so the refusal gives its reason.
template <PropertyContext Ctx, typename Generate, typename Family, typename Model>
    requires OracleBodies<Generate, Family, Model>
              && (::foundation::core::StoringRepeatBody<Generate, Draw&>
                  || ::foundation::core::StoringRepeatBody<Family, oracle_input_t<Generate>>
                  || ::foundation::core::StoringRepeatBody<Model, oracle_input_t<Generate>>)
void oracle(Ctx const& test, PropertyPlan const& plan, ::foundation::core::TextView name, RunCount count,
            Generate&& generate, Family&& family, Model&& model,
            ::foundation::core::Site site = ::foundation::core::Site{}) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A generate, a family or a model that holds a linear value by value binds to
// this overload, so the refusal gives its reason.  The overload tests no call,
// as the twin of call_lent does.
template <PropertyContext Ctx, typename Generate, typename Family, typename Model>
    requires(::foundation::core::LinearBody<Generate> || ::foundation::core::LinearBody<Family>
             || ::foundation::core::LinearBody<Model>)
void oracle(Ctx const& test, PropertyPlan const& plan, ::foundation::core::TextView name, RunCount count,
            Generate&& generate, Family&& family, Model&& model,
            ::foundation::core::Site site = ::foundation::core::Site{}) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

}  // namespace fixy::check
