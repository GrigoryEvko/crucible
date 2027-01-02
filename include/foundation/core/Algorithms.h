#pragma once

// The free operations of the Region family: compare, search and scan a View
// or a TextView, and read the bytes of a plain object.
//
//   equal(a, b)                two Views of one element type, or two texts:
//                              the same count and the same elements in the
//                              same order
//   order(a, b)                two Views of one element type: the
//                              lexicographic order of their elements
//   find(view, value)          the position of the first element equal to
//                              value, or no value
//   find(text, c), find(text, needle)
//                              the position of the first character c, or of
//                              the first run of the characters of needle
//   find_if(view, predicate)   the position of the first element that the
//                              predicate accepts, or no value
//   starts_with, ends_with     a text that begins or ends with a second text
//   find_lower_bound_by_key(view, key, probe)
//                              the first position whose key is not below the
//                              probe, in a View that its key sorts
//   bytes(object)              the bytes of a plain object, as a View of its
//                              size
//   is_window_of(part, whole)  a text whose characters lie inside the
//                              characters of a second text.  The two texts
//                              come in their roles (WindowPartText and
//                              WindowWholeText), so a call cannot swap them
//
// Each operation reads only the elements of its Views, so no operation
// reads past a View.  A position is an index below the count of its View.
// Each operation is total: a search that finds nothing gives an empty
// Option, and no operation ends the process.  A predicate and a key do not
// throw, and a scan calls each one time for each element, in order.
//
// A test of each element or of one element, and a count with a test, are
// terminals of a walk (foundation/core/Walk.h):
// view.walk().any_of(holds), view.walk().all_of(holds) and
// view.walk().filter(keep).count().

#include <foundation/Linear.h>
#include <foundation/core/Choice.h>
#include <foundation/core/CopyElement.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/MemoryCalls.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/Side.h>
#include <foundation/core/Text.h>

#include <compare>
#include <concepts>
#include <cstddef>
#include <type_traits>

namespace foundation::core {

namespace detail {

// An element whose order is the order of its bytes: a byte with no sign.
// order compares a run of such elements with one memcmp.
template <class T>
concept BytewiseOrderedElement = std::same_as<T, unsigned char> || std::same_as<T, std::byte>;

// The largest constant count of bytes for which equal takes a memcmp in line.
inline constexpr std::size_t kInlineEqualBytes = 256;

// A predicate of a scan: it takes an element as a const reference, gives a
// bool, does not throw, and holds no linear value by value.  The door calls
// it many times and ends it, and a call is no consume.  It stores no borrow of
// an element outside the scan, so the View of the scan stays the one road to
// its elements, and it keeps none for its next call (RepeatGates of
// foundation/core/DoorGates.h).
template <class Predicate, class T>
concept ElementPredicate = ::foundation::linear::LentNothrowCall<Predicate&, T const&>
                        && std::same_as<::foundation::linear::lent_result_t<Predicate&, T const&>, bool>
                        && RepeatGates<Predicate, T const&>;

// A predicate or a key function that holds a linear value by value: the
// deleted twin of find_if and of find_lower_bound_by_key binds to it
// (LinearBody of foundation/core/DoorGates.h).  The test reads no call, as
// the twin of call_lent does, so it holds for each element type T.
template <class Function, class T>
concept LinearElementFunction = LinearBody<Function>;

// A predicate or a key function that stores a borrow outside the scan or keeps one
// for its next call: the deleted twin of find_if and of find_lower_bound_by_key
// binds to it (StoringRepeatBody of foundation/core/DoorGates.h).  The capture
// facts come before the call.
template <class Function, class T>
concept StoringElementFunction =
    StoringRepeatBody<Function, T const&> && ::foundation::linear::LentCall<Function&, T const&>;

// A key of an ordered search: an integer or an enumeration, so the order of
// the keys is total.  A floating key is refused, because a NaN is in no
// order.
template <class K>
concept TotalKey = (std::is_integral_v<K> && !std::same_as<K, bool>) || std::is_enum_v<K>;

// A key function: it takes an element as a const reference, gives a total
// key, does not throw, holds no linear value by value, and stores no borrow of
// an element outside the search, for the reasons of ElementPredicate.
template <class Key, class T>
concept KeyOf = ::foundation::linear::LentNothrowCall<Key&, T const&>
             && TotalKey<::foundation::linear::lent_result_t<Key&, T const&>> && RepeatGates<Key, T const&>;

// The first position from 0 to count at which is_below gives false, for the
// lower bound of an ordered search.  is_below takes a position below count,
// and it gives true for each position before the bound and false for each
// other.  The halving of a search: the result is from 0 to count, so an
// is_below of no such order gives a position of no meaning and no read past
// count.  find_lower_bound_by_key and find_lower_bound of
// foundation/core/Sort.h search with it.  Complexity: O(log count) calls.
template <class IsBelow>
[[nodiscard]] constexpr std::size_t first_position_not_below_(std::size_t count, IsBelow const& is_below) noexcept {
    std::size_t low = 0;
    std::size_t high = count;
    while (low < high) {
        std::size_t const middle = low + (high - low) / 2;
        if (::foundation::linear::call_lent(is_below, middle)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

}  // namespace detail

// True when the two Views hold the same count of elements, and each
// element equals the element at the same position of the other View, by
// equal of the Protocol family (foundation/core/Equatable.h).  A float
// compares by its bits.  An element whose equal is the compare of its bytes
// (CompareElement of foundation/core/CopyElement.h), such as an integer, a
// float or an id, compares its bytes as the raw form.  A short count that the
// extent of one View or GCC knows takes the units of a memcmp in line.  Each
// other count is one call of the equality of the memory floor, which searches no
// first difference (equal_constant_bytes_ and equal_bytes_ of
// foundation/core/MemoryCalls.h).  Complexity: O(n).
template <class T, std::size_t LeftExtent, class U, std::size_t RightExtent>
    requires std::same_as<std::remove_const_t<T>, std::remove_const_t<U>> && Equatable<std::remove_const_t<T>>
[[nodiscard]] constexpr bool equal(View<T, LeftExtent> left, View<U, RightExtent> right) noexcept {
    using Element = std::remove_const_t<T>;
    std::size_t const count = left.size();
    if (count != right.size()) return false;
    if (count == 0) return true;
    Element const* const first = first_of_(detail::BaseLayerRead{}, left);
    Element const* const second = first_of_(detail::BaseLayerRead{}, right);
    if constexpr (CompareElement<Element>) {
        if !consteval {
            // The two counts are the same here, so the extent of one View is the count of both.
            constexpr std::size_t extent = LeftExtent != dynamic_extent ? LeftExtent : RightExtent;
            if constexpr (extent != dynamic_extent) {
                return ::foundation::os::detail::equal_constant_bytes_<detail::kInlineEqualBytes,
                                                                       extent * sizeof(Element)>(first, second);
            } else {
                return ::foundation::os::detail::equal_bytes_<detail::kInlineEqualBytes>(first, second,
                                                                                         count * sizeof(Element));
            }
        }
    }
    for (std::size_t index = 0; index < count; ++index) {
        if (!::foundation::core::equal(first[index], second[index])) return false;
    }
    return true;
}

// The lexicographic order of the two Views, by order of the Protocol
// family: the order of the first pair of elements that differ, or, when one
// View is a prefix of the other, the order of the counts.  A float orders by
// the totalOrder of IEEE 754.  A run of unsigned bytes takes one memcmp.
// Complexity: O(n) for the shorter count n.
template <class T, std::size_t LeftExtent, class U, std::size_t RightExtent>
    requires std::same_as<std::remove_const_t<T>, std::remove_const_t<U>> && Orderable<std::remove_const_t<T>>
[[nodiscard]] constexpr std::strong_ordering order(View<T, LeftExtent> left, View<U, RightExtent> right) noexcept {
    using Element = std::remove_const_t<T>;
    std::size_t const left_count = left.size();
    std::size_t const right_count = right.size();
    std::size_t const common = left_count < right_count ? left_count : right_count;
    Element const* const first = first_of_(detail::BaseLayerRead{}, left);
    Element const* const second = first_of_(detail::BaseLayerRead{}, right);
    if constexpr (detail::BytewiseOrderedElement<Element>) {
        if !consteval {
            if (common != 0) {
                int const bytes_order = __builtin_memcmp(first, second, common);
                if (bytes_order != 0) return bytes_order <=> 0;
            }
            return left_count <=> right_count;
        }
    }
    for (std::size_t index = 0; index < common; ++index) {
        std::strong_ordering const step = ::foundation::core::order(first[index], second[index]);
        if (std::is_neq(step)) return step;
    }
    return left_count <=> right_count;
}

// Two Views of elements that hold a secret bind to these two overloads, so the
// refusal gives its reason (the secret rule of foundation/core/Equatable.h).
template <class T, std::size_t LeftExtent, class U, std::size_t RightExtent>
    requires(!Equatable<std::remove_const_t<T>>) && detail::ComparesSecret<std::remove_const_t<T>>
void equal(View<T, LeftExtent> left, View<U, RightExtent> right) = delete(CRUCIBLE_SECRET_COMPARE_REFUSAL);
template <class T, std::size_t LeftExtent, class U, std::size_t RightExtent>
    requires(!Orderable<std::remove_const_t<T>>) && detail::ComparesSecret<std::remove_const_t<T>>
void order(View<T, LeftExtent> left, View<U, RightExtent> right) = delete(CRUCIBLE_SECRET_COMPARE_REFUSAL);

// True when the two texts hold the same characters in the same order.
[[nodiscard]] constexpr bool equal(TextView left, TextView right) noexcept { return left == right; }

// The position of the first element equal to value, or no value.  The scan
// is the scan of contains(value) of a View: detail::scan_for_equal_ of
// foundation/core/Region.h.  Complexity: O(n).
template <class T, std::size_t Extent>
    requires Equatable<std::remove_const_t<T>>
[[nodiscard]] constexpr Option<std::size_t> find(View<T, Extent> view,
                                                 std::type_identity_t<std::remove_const_t<T>> const& value) noexcept {
    return detail::scan_for_equal_(
        view, value, [](std::size_t position) noexcept { return Option<std::size_t>::some(position); },
        []() noexcept { return Option<std::size_t>{none}; });
}

// The search of a long text takes wide steps from x86-64-v3 on.  At a lower level and on
// aarch64, find keeps its loop for each text: at x86-64 a wide form is slower than the
// loop for a match at the first places, and aarch64 has no measurement.
#if defined(__AVX2__)

namespace detail {

inline namespace CRUCIBLE_SIMD_TARGET {

// The most characters of a text whose search stays in line with no wide step.  Most texts of the
// base are shorter, and a call takes as long as about six places of the loop.
inline constexpr std::size_t kInlineSearchText = 32;

// The search of a character in more than kInlineSearchText characters.  The first step tests 16
// places in line, and the call goes on behind them.
[[nodiscard, gnu::always_inline]] inline Option<std::size_t> find_in_long_text_(char const* first, std::size_t size,
                                                                                char character) noexcept {
    constexpr std::size_t step = ::foundation::os::detail::kFirstStepPlaces;
    unsigned char const* const bytes = ::foundation::os::detail::bytes_of_text_(first);
    unsigned char const wanted = __builtin_bit_cast(unsigned char, character);
    std::uint32_t const mask = ::foundation::os::detail::first_step_mask_(bytes, wanted);
    if (mask != 0) return Option<std::size_t>::some(::foundation::os::detail::first_place_of_(mask));
    std::size_t const rest = size - step;
    std::size_t const position = ::foundation::os::detail::find_byte_out_(bytes + step, rest, wanted);
    return position == rest ? Option<std::size_t>{none} : Option<std::size_t>::some(step + position);
}

// True when the needle stands at place.  A short needle takes one character at a time.
[[nodiscard, gnu::always_inline]] inline bool holds_needle_at_(unsigned char const* place, unsigned char const* needle,
                                                               std::size_t needle_size) noexcept {
    if (needle_size >= ::foundation::os::detail::kNeedleWordBytes) {
        return ::foundation::os::detail::has_needle_words_(place, needle, needle_size);
    }
    std::size_t matched = 0;
#pragma GCC novector
    while (matched < needle_size && place[matched] == needle[matched]) {
        ++matched;
    }
    return matched == needle_size;
}

// The search of a needle of kNeedleWordBytes characters or more in a text that stays in line.
[[nodiscard, gnu::always_inline]] inline Option<std::size_t>
find_long_needle_(char const* first, std::size_t size, char const* needle, std::size_t needle_size) noexcept {
    unsigned char const* const bytes = ::foundation::os::detail::bytes_of_text_(first);
    unsigned char const* const wanted = ::foundation::os::detail::bytes_of_text_(needle);
    for (std::size_t start = 0; start <= size - needle_size; ++start) {
        if (::foundation::os::detail::has_needle_words_(bytes + start, wanted, needle_size)) {
            return Option<std::size_t>::some(start);
        }
    }
    return none;
}

// The search of a needle of at most size characters in a text of more than kInlineSearchText
// characters.  The first step tests 16 places in line for the two ends of the needle, and the
// loop compares the needle at the first place that has both.  The call goes on behind that
// place.  A text with fewer places takes the call at once.
[[nodiscard, gnu::always_inline]] inline Option<std::size_t>
find_in_long_text_(char const* first, std::size_t size, char const* needle, std::size_t needle_size) noexcept {
    constexpr std::size_t step = ::foundation::os::detail::kFirstStepPlaces;
    unsigned char const* const bytes = ::foundation::os::detail::bytes_of_text_(first);
    unsigned char const* const wanted = ::foundation::os::detail::bytes_of_text_(needle);
    if (needle_size == 0) return Option<std::size_t>::some(std::size_t{0});
    std::size_t start = 0;
    if (size - needle_size >= step) {
        std::size_t const last = needle_size - 1;
        std::uint32_t const mask = ::foundation::os::detail::first_step_mask_(bytes, wanted[0])
                                 & ::foundation::os::detail::first_step_mask_(bytes + last, wanted[last]);
        start = step;
        if (mask != 0) {
            std::size_t const place = ::foundation::os::detail::first_place_of_(mask);
            if (holds_needle_at_(bytes + place, wanted, needle_size)) return Option<std::size_t>::some(place);
            start = place + 1;
        }
    }
    std::size_t const rest = size - start;
    std::size_t const position = ::foundation::os::detail::find_bytes_out_(bytes + start, rest, wanted, needle_size);
    return position == rest ? Option<std::size_t>{none} : Option<std::size_t>::some(start + position);
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace detail

#endif

// The position of the first character equal to character, or no value.  From x86-64-v3 on,
// GCC would make several wide loops of this one in each caller.  No short text pays
// them back, and a long text takes the wide step above.  Complexity: O(n).
[[nodiscard]] constexpr Option<std::size_t> find(TextView text, char character) noexcept {
    char const* const first = detail::text_first_(text);
#if defined(__AVX2__)
    if !consteval {
        if (text.size() > detail::kInlineSearchText) {
            return detail::find_in_long_text_(first, text.size(), character);
        }
    }
#pragma GCC novector
#endif
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (first[index] == character) return Option<std::size_t>::some(index);
    }
    return none;
}

// The position of the first run of the characters of needle in text, or no
// value.  An empty needle is at position 0.  Complexity: O(n * m) for a
// text of n characters and a needle of m characters.  A long text takes O(n) from
// x86-64-v3 on when the two ends of the needle are rare in it.
[[nodiscard]] constexpr Option<std::size_t> find(TextView text, TextView needle) noexcept {
    std::size_t const size = text.size();
    std::size_t const needle_size = needle.size();
    if (needle_size > size) return none;
    char const* const first = detail::text_first_(text);
    char const* const needle_first = detail::text_first_(needle);
#if defined(__AVX2__)
    if !consteval {
        if (size > detail::kInlineSearchText) {
            return detail::find_in_long_text_(first, size, needle_first, needle_size);
        }
        if (needle_size >= ::foundation::os::detail::kNeedleWordBytes) {
            return detail::find_long_needle_(first, size, needle_first, needle_size);
        }
    }
#endif
    for (std::size_t start = 0; start <= size - needle_size; ++start) {
        std::size_t matched = 0;
#if defined(__AVX2__)
#pragma GCC novector
#endif
        while (matched < needle_size && first[start + matched] == needle_first[matched]) {
            ++matched;
        }
        if (matched == needle_size) return Option<std::size_t>::some(start);
    }
    return none;
}

// The position of the first element that predicate accepts, or no value.
// Complexity: O(n) calls of the predicate.
template <class T, std::size_t Extent, class Predicate>
    requires detail::ElementPredicate<Predicate, std::remove_const_t<T>>
[[nodiscard]] constexpr Option<std::size_t> find_if(View<T, Extent> view, Predicate predicate) noexcept {
    std::remove_const_t<T> const* const first = first_of_(detail::BaseLayerRead{}, view);
    repeat_body_t<Predicate, std::remove_const_t<T> const&>& accepts = predicate;
    for (std::size_t index = 0; index < view.size(); ++index) {
        if (::foundation::linear::call_lent(accepts, first[index])) return Option<std::size_t>::some(index);
    }
    return none;
}

// A predicate that holds a linear value by value binds to this overload, so
// the refusal gives its reason (LinearElementFunction).
template <class T, std::size_t Extent, class Predicate>
    requires detail::LinearElementFunction<Predicate, std::remove_const_t<T>>
void find_if(View<T, Extent> view, Predicate predicate) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A predicate that stores a borrow of an element outside the scan binds to
// this overload, so the refusal gives its reason (StoringElementFunction).
template <class T, std::size_t Extent, class Predicate>
    requires detail::StoringElementFunction<Predicate, std::remove_const_t<T>>
void find_if(View<T, Extent> view, Predicate predicate) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// True when text begins with the characters of prefix.  An empty prefix
// gives true.  The compare is the == of two texts, so a short prefix that GCC
// knows stands in line in the caller.  Complexity: O(m) for a prefix of m
// characters.
[[nodiscard, gnu::always_inline]] constexpr bool starts_with(TextView text, TextView prefix) noexcept {
    std::size_t const prefix_size = prefix.size();
    return prefix_size <= text.size() && text.prefix_up_to(prefix_size) == prefix;
}

// True when text ends with the characters of suffix.  An empty suffix gives
// true.  The compare is the == of two texts, as in starts_with.  Complexity:
// O(m) for a suffix of m characters.
[[nodiscard, gnu::always_inline]] constexpr bool ends_with(TextView text, TextView suffix) noexcept {
    std::size_t const size = text.size();
    std::size_t const suffix_size = suffix.size();
    return suffix_size <= size && text.suffix_after(size - suffix_size) == suffix;
}

// The roles of the two texts of is_window_of (foundation/core/Side.h).
namespace side {

// The text that can lie inside the other text.
struct WindowPart final {};

// The text that can hold the other text.
struct WindowWhole final {};

}  // namespace side

// The two texts of is_window_of in their roles.
using WindowPartText = Side<side::WindowPart, TextView>;
using WindowWholeText = Side<side::WindowWhole, TextView>;

// True when each character of part lies inside whole: the first address of
// part is at or after the first address of whole, and the end of part is at
// or before the end of whole.  The query reads the addresses and no
// character, so a text of a different object with the same characters is no
// window.  An empty part is a window when its address lies from the first
// address of whole to the end of whole, so an empty part at the end of whole
// is a window.  The empty text with no address, such as a default TextView,
// is a window only of a text with no address.
//
// The query is offset_of of foundation/core/Region.h over the characters of
// the two texts.  At run time, offset_of compares the two address ranges as
// integers.  A relational compare of two pointers into different objects
// has no specified result in C++, but a compare of two integers has one.
// Thus a text of a different object gives false, and the compare has no
// undefined behavior.  In a constant evaluation, an empty part of a different
// object can meet a compare with the address one past the end of whole, and
// such a call does not compile.  Complexity: O(1), two compares, at run
// time, and O(whole.size()) in a constant evaluation.
[[nodiscard]] constexpr bool is_window_of(WindowPartText const& part, WindowWholeText const& whole) noexcept {
    TextView const part_text = part.value();
    TextView const whole_text = whole.value();
    View<char const> const part_view = detail::view_of_text_(part_text);
    View<char const> const whole_view = detail::view_of_text_(whole_text);
    return offset_of(whole_view, part_view).is_some();
}

// The first position whose key is not below probe.  The View must be in
// the order of its keys, from the lowest key.  The result is a position
// from 0 to the count of the View, so a View in a different order gives a
// position of no meaning, and no read past the View.  The key function runs
// one time for each step.  Complexity: O(log n).
template <class T, std::size_t Extent, class Key>
    requires detail::KeyOf<Key, std::remove_const_t<T>>
[[nodiscard]] constexpr std::size_t
find_lower_bound_by_key(View<T, Extent> view, Key key,
                        ::foundation::linear::lent_result_t<Key&, std::remove_const_t<T> const&> probe) noexcept {
    std::remove_const_t<T> const* const first = first_of_(detail::BaseLayerRead{}, view);
    repeat_body_t<Key, std::remove_const_t<T> const&>& key_of = key;
    return detail::first_position_not_below_(view.size(), [&key_of, first, &probe](std::size_t position) noexcept {
        return ::foundation::linear::call_lent(key_of, first[position]) < probe;
    });
}

// A key function that holds a linear value by value binds to this overload,
// so the refusal gives its reason (LinearElementFunction).
template <class T, std::size_t Extent, class Key, class Probe>
    requires detail::LinearElementFunction<Key, std::remove_const_t<T>>
void find_lower_bound_by_key(View<T, Extent> view, Key key, Probe probe) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A key function that stores a borrow of an element outside the search binds to
// this overload, so the refusal gives its reason (StoringElementFunction).
template <class T, std::size_t Extent, class Key, class Probe>
    requires detail::StoringElementFunction<Key, std::remove_const_t<T>>
void find_lower_bound_by_key(View<T, Extent> view, Key key, Probe probe) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// An object whose bytes are its whole value: each byte is a value byte, and
// the walk of Scalar accepts its type, so it holds no pointer, no
// reference, no union, no bit-field, no empty class and no sealed class.
// Its bytes then reach a hash or a wire with no padding and no address.  It
// holds no cell that threads write, because a View reads with plain accesses.
template <class T>
concept ByteImageable = std::is_trivially_copyable_v<T> && std::has_unique_object_representations_v<T>
                     && detail::is_plain_at(^^T) && (!HoldsSharedCell<T>);

// The bytes of object, as a View of its size.  The View borrows object, so
// the bytes of a temporary are refused: the View would dangle at the end of
// the full expression.  The cast of the address is no constant expression,
// so the operation is not constexpr.
template <ByteImageable T>
[[nodiscard]] View<std::byte const, sizeof(T)> bytes(T const& object) noexcept {
    return detail::storage_of_object_(object);
}

template <ByteImageable T>
void bytes(T const&&) = delete("the bytes of a temporary object dangle at the end of the full expression");

// The twin asks the accepted case first.  GCC 16 asks the last candidate first, and
// after a read of the members of a closure it gives a different answer for the two
// traits of ByteImageable.  So those traits must come before the read.
template <class T>
    requires(!ByteImageable<T>) && HoldsSharedCell<T>
void bytes(T const& object) = delete(CRUCIBLE_SHARED_CELL_REFUSAL);

}  // namespace foundation::core
