// The compile-time checks of foundation/core/Region.h.

#include <foundation/core/Region.h>

#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/Grow.h>
#include <foundation/core/List.h>
#include <foundation/core/Verbs.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::region_checks {

struct Record {
    std::uint64_t key = 0;
    std::uint32_t count = 0;
    std::uint32_t flags = 0;
};

struct NotCopyable {
    NotCopyable() = default;
    NotCopyable(NotCopyable const&) = delete;
    NotCopyable& operator=(NotCopyable const&) = delete;
};

enum class Shade : std::uint8_t {
    dark,
    light,
    bright
};

// A record of one byte.
struct Tint {
    std::uint8_t level = 0;
};

// One byte of two bit-fields.
struct Halves {
    std::uint8_t low : 4 = 0;
    std::uint8_t high : 4 = 0;
};

struct Empty {};

// A pointer and a count, or a pointer alone for a fixed extent.
static_assert(sizeof(View<int>) == 2 * sizeof(void*));
static_assert(sizeof(View<int, 16>) == sizeof(void*));
static_assert(sizeof(View<Record, 65536>) == sizeof(void*));
// The count has a type of its own, and a View lends no part of its own bytes.  So a View of counts
// borrows no part of a View that ends.  A reference to the ended View itself does.
static_assert(BorrowsNoRvalueArgument<View<std::size_t const>, View<std::size_t const>>);
static_assert(BorrowsNoPart<std::size_t const&, View<int>>);
static_assert(!BorrowsNoPart<View<int const> const&, View<int const>>);
// The type of a View of a fixed extent tells its count, so the count is a constant also for a
// View that is a parameter.  The initializer of the constant states it.
[[nodiscard]] constexpr std::size_t read_fixed_count(View<int, 4> const run) noexcept {
    constexpr std::size_t kCount = run.size();
    return kCount;
}
static_assert(noexcept(read_fixed_count(std::declval<View<int, 4>>())));
// A cursor holds its place and the end of its View.
static_assert(sizeof(ViewCursor<int>) == 2 * sizeof(void*));

// An Option of a View has the size of the View: the niche marks the empty
// state.
static_assert(sizeof(Option<View<int>>) == sizeof(View<int>));
static_assert(sizeof(Option<View<int, 16>>) == sizeof(void*));
static_assert(option_form_of<View<int>> == OptionForm::niche);
static_assert(option_form_of<View<int, 16>> == OptionForm::niche);
static_assert(std::is_trivially_copy_constructible_v<Option<View<int>>>);
static_assert(std::is_trivially_destructible_v<Option<View<int, 16>>>);

// The seal refuses std::bit_cast and a lifetime start over bytes, and the
// copy and the destructor stay trivial for the ABI.
static_assert(!std::is_trivially_copyable_v<View<int>>);
static_assert(std::is_trivially_copy_constructible_v<View<int>>);
static_assert(std::is_trivially_destructible_v<View<int>>);
static_assert(!std::is_trivially_copyable_v<ViewCursor<int>>);

// No pointer becomes a View, and no count does.
static_assert(!std::is_constructible_v<View<int>, int*, std::size_t>);
static_assert(!std::is_constructible_v<View<int, 4>, int*>);
static_assert(!std::is_default_constructible_v<View<int, 4>>);
static_assert(std::is_default_constructible_v<View<int>>);
static_assert(!std::is_constructible_v<ViewCursor<int>, int*>);
static_assert(!std::is_constructible_v<ViewCursor<int>, int*, int*>);

// take_next steps a cursor that the caller keeps.  Its Option has the size
// of a pointer, and its Ref reads a const element, also through a cursor that
// writes.  The fixtures neg_core_view_take_next_const_cursor and
// neg_core_view_take_next_temporary_cursor show the refusal of a const cursor
// and of a temporary one.
template <class Taken>
inline constexpr bool targets_const_ = false;
template <class Target, class Brand>
inline constexpr bool targets_const_<Option<Ref<Target, Brand>>> = std::is_const_v<Target>;
static_assert(targets_const_<decltype(take_next(std::declval<ViewCursor<int>&>()))>);
static_assert(sizeof(decltype(take_next(std::declval<ViewCursor<int>&>()))) == sizeof(void*));

// The conversions: a const added, a fixed extent dropped.  Never the other
// way.
static_assert(std::is_convertible_v<View<int>, View<int const>>);
static_assert(std::is_convertible_v<View<int, 8>, View<int>>);
static_assert(std::is_convertible_v<View<int, 8>, View<int const>>);
static_assert(std::is_convertible_v<View<int, 8>, View<int const, 8>>);
static_assert(!std::is_convertible_v<View<int const>, View<int>>);
static_assert(!std::is_constructible_v<View<int>, View<int const>>);
static_assert(!std::is_convertible_v<View<int>, View<int, 8>>);
static_assert(!std::is_convertible_v<View<int, 4>, View<int, 8>>);
static_assert(!std::is_convertible_v<View<int>, View<long>>);

// The element and the extent gates.
static_assert(ViewElement<int> && ViewElement<int const> && ViewElement<Record> && ViewElement<NotCopyable>);
static_assert(!ViewElement<int&>);
static_assert(!ViewElement<int[2]>);
static_assert(!ViewElement<int volatile>);
static_assert(!ViewElement<void>);
static_assert(ViewExtent<int, dynamic_extent> && ViewExtent<int, 1>);
static_assert(!ViewExtent<int, 0>);
static_assert(ViewExtent<int, max_view_count(sizeof(int))>);
static_assert(!ViewExtent<int, max_view_count(sizeof(int)) + 1>);

// The probe is a variable template and not a concept, because it gates
// nothing: it asks which pairs of Views copy accepts.
template <class Dst, class Src>
constexpr bool copy_accepts = requires(Dst dst, Src src) { copy(dst, src); };
// copy, copy_within and fill write only an element that is a CopyElement.  The
// checks of foundation/core/CopyElement.h hold each kind.
struct WithGap {
    std::uint8_t tag = 0;
    std::uint32_t word = 0;
};
template <class Dst, class Value>
constexpr bool fill_accepts = requires(Dst dst, Value const& value) { fill(dst, value); };
static_assert(copy_accepts<View<Record>, View<Record const>> && fill_accepts<View<Record>, Record>);
static_assert(!copy_accepts<View<NotCopyable>, View<NotCopyable const>>
              && !fill_accepts<View<NotCopyable>, NotCopyable>);
static_assert(!copy_accepts<View<WithGap>, View<WithGap const>> && !fill_accepts<View<WithGap>, WithGap>);
static_assert(!copy_accepts<View<int*>, View<int* const>> && !fill_accepts<View<int*>, int*>);
static_assert(copy_accepts<View<int>, View<int const>>);
static_assert(copy_accepts<View<int>, View<int>>);
static_assert(copy_accepts<View<int, 4>, View<int const, 4>>);
static_assert(copy_accepts<View<int>, View<int, 4>>);
static_assert(!copy_accepts<View<int, 4>, View<int, 8>>);
static_assert(!copy_accepts<View<int, 4>, View<int>>);
static_assert(!copy_accepts<View<int const>, View<int const>>);
static_assert(!copy_accepts<View<int>, View<long>>);

// fill writes an element of one byte as its byte when decode reads the byte as
// the whole value.  A wider element, a bit-field and an empty class keep the
// loop, so their fill takes no store fact.
static_assert(detail::ByteFillElement<std::uint8_t> && detail::ByteFillElement<char> && detail::ByteFillElement<bool>);
static_assert(detail::ByteFillElement<Shade> && detail::ByteFillElement<std::byte> && detail::ByteFillElement<Tint>);
static_assert(!detail::ByteFillElement<std::uint16_t> && !detail::ByteFillElement<Record>);
static_assert(!detail::ByteFillElement<Halves> && !detail::ByteFillElement<Empty>);
// fill writes the units of a class whose parts have different sizes.  A class of words,
// a class of at most eight bytes and a scalar keep the loop of the value.
struct ThreeWords {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
};
static_assert(detail::UnitFilledElement<Record> && !detail::UnitFilledElement<ThreeWords>);
static_assert(!detail::UnitFilledElement<Tint> && !detail::UnitFilledElement<Empty>);
static_assert(!detail::UnitFilledElement<std::uint64_t> && !detail::UnitFilledElement<View<int>>);
template <class Dst, class Value, class Fact>
constexpr bool fill_takes_fact =
    requires(Dst dst, Value const& value, Fact fact) { fill(std::move(dst), value, fact); };
static_assert(fill_takes_fact<View<std::uint8_t>, std::uint8_t, StoreFact<::foundation::os::StoreClass::past_caches>>);
static_assert(fill_takes_fact<View<bool, 4>, bool, StoreFact<::foundation::os::StoreClass::through_caches>>);
static_assert(
    fill_takes_fact<View<std::uint32_t>, std::uint32_t, StoreFact<::foundation::os::StoreClass::by_start_fact>>);
static_assert(
    !fill_takes_fact<View<std::uint32_t>, std::uint32_t, StoreFact<::foundation::os::StoreClass::past_caches>>);
static_assert(!fill_takes_fact<View<std::uint8_t>, std::uint8_t, bool>);

// The windows in a constant evaluation, over one constant object, which is
// a run of one element.
constexpr int single_value = 7;

[[nodiscard]] consteval int sum_of(View<int const> view) noexcept {
    int total = 0;
    for (int const value : view) {
        total += value;
    }
    return total;
}

[[nodiscard]] consteval View<int const> single_view() noexcept {
    return View<int const>{detail::view_of_object_(single_value)};
}

static_assert(single_view().size() == 1);
static_assert(sum_of(single_view()) == 7);
static_assert(sum_of(single_view().window(0, 1).expect("the window fits")) == 7);
static_assert(single_view().window(1, 0).is_some());
static_assert(single_view().window(1, 0).expect("the empty window fits").size() == 0);
static_assert(single_view().window(0, 2).is_none());
static_assert(single_view().window(2, 0).is_none());
static_assert(single_view().window(1, dynamic_extent).is_none());
static_assert(single_view().window<1>(0).is_some());
static_assert(single_view().window<1>(1).is_none());
static_assert(sum_of(single_view().window<1>(0).expect("the fixed window fits")) == 7);
static_assert(sum_of(View<int const>{}) == 0);

// prefix_up_to is total: a count past the size gives the whole View, and the
// prefix starts at the first element.
static_assert(single_view().prefix_up_to(0).size() == 0);
static_assert(sum_of(single_view().prefix_up_to(1)) == 7);
static_assert(sum_of(single_view().prefix_up_to(2)) == 7);
static_assert(single_view().prefix_up_to(dynamic_extent).size() == 1);
static_assert(View<int const>{}.prefix_up_to(5).size() == 0);
static_assert(sum_of(detail::view_of_object_(single_value).prefix_up_to(4)) == 7, "a View of a fixed extent too");

// prefix of an index of the extent plus one: each count from zero to the
// extent, with no check.  A View of the dynamic extent has no such door.
static_assert(detail::view_of_object_(single_value).prefix(index<0>()).size() == 0);
static_assert(sum_of(detail::view_of_object_(single_value).prefix(index<1>())) == 7);
template <class Viewed>
concept TakesIndexPrefix = requires(Viewed viewed) { viewed.prefix(index<0>()); };
static_assert(TakesIndexPrefix<View<int const, 1>>);
static_assert(!TakesIndexPrefix<View<int const>>);

// suffix_after is the rest of prefix_up_to, and it is total too: a count at or
// past the size gives the empty View at the end.
static_assert(sum_of(single_view().suffix_after(0)) == 7);
static_assert(single_view().suffix_after(1).size() == 0);
static_assert(single_view().suffix_after(dynamic_extent).size() == 0);
static_assert(View<int const>{}.suffix_after(5).size() == 0);
static_assert(sum_of(detail::view_of_object_(single_value).suffix_after(0)) == 7, "a View of a fixed extent too");

// is_empty is true only for a View of no element.  A View of a fixed extent
// always holds an element, because a fixed extent of zero names no View: the
// constant of a fixed extent is false, and no View of the extent zero gives
// true.
static_assert(View<int const>{}.is_empty());
static_assert(!single_view().is_empty());
static_assert(single_view().window(1, 0).expect("the empty window fits").is_empty());
static_assert(single_view().prefix_up_to(0).is_empty());
static_assert(!detail::view_of_object_(single_value).is_empty(), "a View of a fixed extent holds its elements");
template <std::size_t Extent>
constexpr bool names_view_of_extent = requires { typename View<int, Extent>; };
static_assert(names_view_of_extent<1> && names_view_of_extent<dynamic_extent>);
static_assert(!names_view_of_extent<0>, "no View of the fixed extent zero exists, so none is empty");
static_assert(std::is_same_v<decltype(View<int>{}.is_empty()), bool>);
static_assert(noexcept(View<int>{}.is_empty()));

// first and last give the first and the last element of a View as get gives
// an element: an Option of a Ref for each extent, and no value for a View of
// no element.
static_assert(View<int const>{}.first().is_none() && View<int const>{}.last().is_none());
static_assert(*single_view().first().expect("the View holds one element") == 7);
static_assert(*single_view().last().expect("the View holds one element") == 7);
static_assert(single_view().prefix_up_to(0).first().is_none() && single_view().prefix_up_to(0).last().is_none());
static_assert(*detail::view_of_object_(single_value).first().expect("a fixed extent holds an element") == 7);
static_assert(*detail::view_of_object_(single_value).last().expect("a fixed extent holds an element") == 7);
template <class Found>
constexpr bool is_option_of_ref_of_const_int = false;
template <class Brand>
constexpr bool is_option_of_ref_of_const_int<Option<Ref<int const, Brand>>> = true;
static_assert(is_option_of_ref_of_const_int<decltype(single_view().first())>);
static_assert(is_option_of_ref_of_const_int<decltype(single_view().last())>);
static_assert(is_option_of_ref_of_const_int<decltype(single_view().get(0))>);
static_assert(is_option_of_ref_of_const_int<decltype(detail::view_of_object_(single_value).first())>,
              "a View of a fixed extent gives the Option too");
static_assert(is_option_of_ref_of_const_int<decltype(detail::view_of_object_(single_value).last())>,
              "a View of a fixed extent gives the Option too");
static_assert(noexcept(single_view().first()) && noexcept(single_view().last()));

// Each call gives a Ref of a fresh brand, and the Refs of first, of last and
// of get at the same position reach one element.
consteval bool first_and_last_reach_the_ends() {
    FixedArray<int, 3> const numbers{4, 5, 6};
    View<int const> const view{numbers.view()};
    auto const first = view.first().expect("the View holds three elements");
    auto const first_again = view.first().expect("the View holds three elements");
    auto const last = view.last().expect("the View holds three elements");
    auto const last_again = view.last().expect("the View holds three elements");
    return *first == 4 && *last == 6 && !std::same_as<decltype(first), decltype(first_again)>
        && !std::same_as<decltype(last), decltype(last_again)> && same_object(first, first_again)
        && same_object(last, last_again) && same_object(first, view.get(0).expect("the first position"))
        && same_object(last, view.get(2).expect("the last position")) && !same_object(first, last);
}
static_assert(first_and_last_reach_the_ends());

// No caller names the brand of first or of last: the pack takes each explicit
// argument, and the verb refuses a pack with an argument.
struct NamedBrand final {};
template <class Viewed>
constexpr bool names_brand_of_first = requires(Viewed view) { view.template first<NamedBrand>(); };
template <class Viewed>
constexpr bool names_brand_of_last = requires(Viewed view) { view.template last<NamedBrand>(); };
static_assert(!names_brand_of_first<View<int const>> && !names_brand_of_last<View<int const>>);
static_assert(!names_brand_of_first<View<int, 4>> && !names_brand_of_last<View<int, 4>>);

// contains is true when an element equals the value, by equal of the Protocol
// family, for each extent, and false for a View of no element.
static_assert(single_view().contains(7) && !single_view().contains(8));
static_assert(!View<int const>{}.contains(7));
static_assert(!single_view().prefix_up_to(0).contains(7));
static_assert(detail::view_of_object_(single_value).contains(7) && !detail::view_of_object_(single_value).contains(0));
static_assert(std::is_same_v<decltype(single_view().contains(7)), bool>);
static_assert(noexcept(single_view().contains(7)));

// The scan stops at the first equal element, reads a window alone, and
// compares a float by its bits: the two zeros differ.
consteval bool contains_reads_each_element() {
    FixedArray<int, 5> const numbers{3, 1, 4, 1, 5};
    View<int const> const view{numbers.view()};
    View<int const> const middle = view.window(1, 3).expect("three elements fit");
    FixedArray<double, 2> const reals{0.0, 1.5};
    return view.contains(3) && view.contains(1) && view.contains(5) && !view.contains(2) && middle.contains(4)
        && !middle.contains(3) && !middle.contains(5) && numbers.view().contains(4) && reals.view().contains(0.0)
        && !reals.view().contains(-0.0);
}
static_assert(contains_reads_each_element());

// contains and find of foundation/core/Algorithms.h are one scan, which gives
// each caller its own answer: the first equal element gives found(position),
// and a View with no equal element gives missing().
consteval bool scan_gives_each_answer() {
    FixedArray<int, 4> const numbers{6, 7, 8, 7};
    View<int const> const view{numbers.view()};
    auto const position_of = [view](int value) noexcept {
        return detail::scan_for_equal_(
            view, value, [](std::size_t position) noexcept { return position; },
            []() noexcept { return dynamic_extent; });
    };
    return position_of(6) == 0 && position_of(7) == 1 && position_of(8) == 2 && position_of(5) == dynamic_extent
        && find(view, 7).expect("the View holds the value") == 1 && find(view, 5).is_none() && view.contains(7)
        && !view.contains(5);
}
static_assert(scan_gives_each_answer());

// An element with no equal of the Protocol family has no contains.
template <class Viewed, class Value>
constexpr bool has_contains = requires(Viewed view, Value value) { view.contains(value); };
static_assert(has_contains<View<int>, int> && has_contains<View<int const, 4>, int>);
static_assert(has_contains<View<double const>, double> && has_contains<View<Shade const>, Shade>);
static_assert(!has_contains<View<Record const>, Record> && !has_contains<View<NotCopyable const>, NotCopyable const&>);

// fill in a constant evaluation keeps the loop.  Each case fills a run of
// one element, through a View of a dynamic extent and of the fixed extent 1.
template <class T>
[[nodiscard]] consteval T filled(T initial, T value) noexcept {
    T element = initial;
    fill(View<T>{detail::view_of_object_(element)}, value);
    return element;
}

template <class T>
[[nodiscard]] consteval T filled_fixed(T initial, T value) noexcept {
    T element = initial;
    fill(detail::view_of_object_(element), value);
    return element;
}

static_assert(filled<std::uint8_t>(0x11, 0xA5) == 0xA5);
static_assert(filled<Tint>(Tint{3}, Tint{200}).level == 200);
static_assert(filled<bool>(false, true) && !filled<bool>(true, false));
static_assert(filled<Shade>(Shade::dark, Shade::bright) == Shade::bright);
static_assert(filled<std::uint64_t>(1, 0x0123456789ABCDEFu) == 0x0123456789ABCDEFu);
static_assert(filled_fixed<std::uint8_t>(1, 2) == 2);
static_assert(filled_fixed<bool>(true, false) == false);
static_assert(filled_fixed<Shade>(Shade::bright, Shade::light) == Shade::light);

// The empty View has no buffer, and its fill writes nothing.
[[nodiscard]] consteval bool fills_empty_views() noexcept {
    fill(View<std::uint8_t>{}, std::uint8_t{7});
    fill(View<bool>{}, true);
    fill(View<std::uint64_t>{}, std::uint64_t{7});
    return true;
}
static_assert(fills_empty_views());

// A cursor never leaves its View: a read at the end and a step past the
// end call the fatal exit, which is not a constant expression.
[[nodiscard]] consteval int read_after_steps(int steps) noexcept {
    auto cursor = single_view().begin();
    for (int step = 0; step < steps; ++step) {
        ++cursor;
    }
    return *cursor;
}
template <int Steps>
concept ReadsInside = requires { typename std::integral_constant<int, read_after_steps(Steps)>; };
static_assert(ReadsInside<0>);
static_assert(!ReadsInside<1>);
static_assert(!ReadsInside<2>);

// An Option of a window of a text has the size of a TextView: the niche
// marks the empty state.
static_assert(sizeof(Option<TextView>) == sizeof(TextView));
static_assert(option_form_of<TextView> == OptionForm::niche);
static_assert(std::is_same_v<decltype(TextView{}.window(0, 0)), Option<TextView>>);
static_assert(std::is_same_v<decltype(TextView{}.begin()), ViewCursor<char const>>);

// The loop and the windows of a text in a constant evaluation.
[[nodiscard]] consteval std::size_t digits_of(TextView text) noexcept {
    std::size_t count = 0;
    for (char const character : text) {
        if (character >= '0' && character <= '9') ++count;
    }
    return count;
}

static_assert(digits_of(TextView{"cpu12-15"}) == 4);
static_assert(digits_of(TextView{}) == 0);
static_assert(TextView{"cpulist"}.window(3, 4).expect("the window fits") == TextView{"list"});
static_assert(TextView{"cpulist"}.window(7, 0).expect("the empty window fits") == TextView{});
static_assert(TextView{"cpulist"}.window(7, 1).is_none());
static_assert(TextView{"cpulist"}.window(8, 0).is_none());
static_assert(TextView{"cpulist"}.window(1, dynamic_extent).is_none());
static_assert(TextView{}.window(0, 0).is_some());
// suffix_after of a text is total, as suffix_after of a View.
static_assert(TextView{"cpulist"}.suffix_after(3) == TextView{"list"});
static_assert(TextView{"cpulist"}.suffix_after(7) == TextView{});
static_assert(TextView{"cpulist"}.suffix_after(dynamic_extent) == TextView{});
static_assert(TextView{}.suffix_after(1) == TextView{});
// prefix_up_to of a text is total, and suffix_after gives its rest.
static_assert(TextView{"cpulist"}.prefix_up_to(3) == TextView{"cpu"});
static_assert(TextView{"cpulist"}.prefix_up_to(7) == TextView{"cpulist"});
static_assert(TextView{"cpulist"}.prefix_up_to(dynamic_extent) == TextView{"cpulist"});
static_assert(TextView{"cpulist"}.prefix_up_to(0) == TextView{});
static_assert(TextView{}.prefix_up_to(1) == TextView{});
static_assert(TextView{"cpulist"}.prefix_up_to(3).size() + TextView{"cpulist"}.suffix_after(3).size() == 7);

// A cursor of a text never leaves the text, as a cursor of a View.
[[nodiscard]] consteval char read_text_after_steps(int steps) noexcept {
    auto cursor = TextView{"ab"}.begin();
    for (int step = 0; step < steps; ++step) {
        ++cursor;
    }
    return *cursor;
}
template <int Steps>
concept ReadsInsideText = requires { typename std::integral_constant<char, read_text_after_steps(Steps)>; };
static_assert(ReadsInsideText<1>);
static_assert(!ReadsInsideText<2>);
static_assert(!ReadsInsideText<3>);

// A FixedText gives the loop over its characters, and clear() empties it.
[[nodiscard]] consteval std::size_t characters_after_clear(bool clears) noexcept {
    FixedText<8> text;
    text_resize_(text, 3);
    if (clears) text.clear();
    std::size_t count = 0;
    for ([[maybe_unused]] char const character : text) {
        ++count;
    }
    return count;
}
static_assert(characters_after_clear(false) == 3);
static_assert(characters_after_clear(true) == 0);
template <class Text>
concept LoopsOverTemporary = requires { static_cast<Text&&>(std::declval<Text>()).begin(); };
static_assert(!LoopsOverTemporary<FixedText<8>>);

// The iteration verbs in a constant evaluation, over the View of an array.
[[nodiscard]] consteval int reverse_digits() noexcept {
    FixedArray<int, 4> const digits{1, 2, 3, 4};
    int number = 0;
    for (int const digit : digits.view().reverse()) {
        number = number * 10 + digit;
    }
    return number;
}
static_assert(reverse_digits() == 4321);

// Each window of three of five elements: the first and the last element of
// each run, and the count of the runs.
[[nodiscard]] consteval int window_marks() noexcept {
    FixedArray<int, 5> const values{1, 2, 3, 4, 5};
    int marks = 0;
    int count = 0;
    for (View<int const, 3> const run : values.windows<3>()) {
        marks += run.at(index<0>()) * 100 + run.at(index<2>());
        ++count;
    }
    return marks * 10 + count;
}
static_assert(window_marks() == (103 + 204 + 305) * 10 + 3);

// The chunks of two of five elements, and the rest of one element.
[[nodiscard]] consteval int chunk_sums() noexcept {
    FixedArray<int, 5> const values{1, 2, 3, 4, 5};
    int total = 0;
    int count = 0;
    auto const runs = values.chunks<2>();
    for (View<int const, 2> const run : runs) {
        total += run.at(index<0>()) * 10 + run.at(index<1>());
        ++count;
    }
    int rest_total = 0;
    for (int const value : runs.rest()) {
        rest_total += value;
    }
    return total * 1000 + count * 100 + rest_total * 10 + static_cast<int>(runs.rest().size());
}
static_assert(chunk_sums() == (12 + 34) * 1000 + 2 * 100 + 5 * 10 + 1);

// A View with fewer elements than a window gives no window, and an empty
// View gives no element and no run.
[[nodiscard]] consteval int turns_of_short_views() noexcept {
    FixedArray<int, 2> const pair{7, 8};
    int turns = 0;
    for ([[maybe_unused]] View<int const, 3> const run : View<int const>{pair.view()}.windows<3>()) {
        ++turns;
    }
    for ([[maybe_unused]] int const value : View<int const>{}.reverse()) {
        ++turns;
    }
    for ([[maybe_unused]] View<int const, 2> const run : View<int const>{}.chunks<2>()) {
        ++turns;
    }
    return turns + static_cast<int>(View<int const>{}.chunks<2>().rest().size());
}
static_assert(turns_of_short_views() == 0);

// A fixed extent refuses a window or a chunk past it at compile time, and a
// width of zero is no width.  A loop over a temporary array is refused.
template <class Elements, std::size_t Width>
concept HasWindows = requires(Elements elements) { elements.template windows<Width>(); };
template <class Elements, std::size_t Width>
concept HasChunks = requires(Elements elements) { elements.template chunks<Width>(); };
static_assert(HasWindows<View<int, 4>, 4> && !HasWindows<View<int, 4>, 5> && !HasWindows<View<int>, 0>);
static_assert(HasChunks<View<int, 4>, 1> && !HasChunks<View<int, 4>, 5> && !HasChunks<View<int>, 0>);
static_assert(HasWindows<View<int>, 1000>);
template <class Array>
concept ReversesTemporary = requires { std::declval<Array>().reverse(); };
static_assert(!ReversesTemporary<FixedArray<int, 4>> && ReversesTemporary<FixedArray<int, 4>&>);

// A cursor of a verb never leaves its loop: a read at the end calls the
// fatal exit, which is not a constant expression.
[[nodiscard]] consteval int read_reverse_after_steps(int steps) noexcept {
    FixedArray<int, 2> const pair{7, 8};
    auto cursor = pair.reverse().begin();
    for (int step = 0; step < steps; ++step) {
        ++cursor;
    }
    return *cursor;
}
template <int Steps>
concept ReadsInsideReverse = requires { typename std::integral_constant<int, read_reverse_after_steps(Steps)>; };
static_assert(ReadsInsideReverse<1> && !ReadsInsideReverse<2> && !ReadsInsideReverse<3>);
static_assert(read_reverse_after_steps(0) == 8 && read_reverse_after_steps(1) == 7);

// The cursors of the four root stages take their end test and their two
// checks from the places of foundation/core/Cursor.h, a member of each
// cursor.  Each cursor keeps the size of its two positions, the seal of its
// places and its closed constructor.
using ReversePlaces = detail::CursorPlaces<detail::ReverseCursor<int>, int*>;
static_assert(sizeof(ReversePlaces) == 2 * sizeof(void*));
static_assert(sizeof(detail::ReverseCursor<int>) == 2 * sizeof(void*));
static_assert(sizeof(detail::WindowCursor<int, 2>) == 2 * sizeof(void*));
static_assert(sizeof(detail::ChunkCursor<int, 2>) == 2 * sizeof(void*));
static_assert(!std::is_trivially_copyable_v<detail::ReverseCursor<int>>);
static_assert(std::is_trivially_copy_constructible_v<detail::WindowCursor<int, 2>>);
static_assert(std::is_trivially_destructible_v<detail::ChunkCursor<int, 2>>);
static_assert(!std::is_default_constructible_v<detail::ReverseCursor<int>>);
static_assert(!std::is_constructible_v<detail::ReverseCursor<int>, int*, int*>);
static_assert(!std::is_constructible_v<detail::WindowCursor<int, 2>, int*, int*>);
static_assert(!std::is_constructible_v<detail::ChunkCursor<int, 2>, int*, int*>);

// The places alone have no read and no step, and a cursor of one stage does
// not compare with a cursor of a different stage.
template <class Cursor>
concept ReadsCursor = requires(Cursor const& cursor) { *cursor; };
template <class Cursor>
concept StepsCursor = requires(Cursor& cursor) { ++cursor; };
template <class Left, class Right>
concept ComparesCursors = requires(Left const& left, Right const& right) { left == right; };

// The cursor of an enumerate loop holds the first element of its View and the
// two positions.  Its aliases are local to the body, so no fresh brand
// leaves the scope of its call.
[[nodiscard]] consteval bool enumerate_cursor_holds_its_places() noexcept {
    using Cursor = decltype(std::declval<View<int, 4>>().enumerate().begin());
    return sizeof(Cursor) == 3 * sizeof(void*)
        && !std::is_trivially_copyable_v<Cursor> && std::is_trivially_copy_constructible_v<Cursor>
        && !std::is_default_constructible_v<Cursor> && !std::is_constructible_v<Cursor, View<int>, std::size_t>
        && ReadsCursor<Cursor> && StepsCursor<Cursor> && ComparesCursors<Cursor, Cursor>;
}
static_assert(enumerate_cursor_holds_its_places());
static_assert(ReadsCursor<detail::ReverseCursor<int>> && StepsCursor<detail::ReverseCursor<int>>);
static_assert(!ReadsCursor<ReversePlaces> && !StepsCursor<ReversePlaces>);
static_assert(ComparesCursors<detail::ReverseCursor<int>, detail::ReverseCursor<int>>);
static_assert(ComparesCursors<detail::ChunkCursor<int, 2>, detail::ChunkCursor<int, 2>>);
static_assert(!ComparesCursors<detail::ReverseCursor<int>, detail::WindowCursor<int, 2>>);
static_assert(!ComparesCursors<detail::WindowCursor<int, 2>, detail::ChunkCursor<int, 2>>);
static_assert(!ComparesCursors<detail::ReverseCursor<int>, detail::ReverseCursor<int const>>);

// The end of the loop of a stage is no cursor: it has no read and no step,
// and the type of end() of a walk is the End of its cursor.  A cursor
// compares with its End from each side, and two Ends do not compare.  An End
// holds one position and the seal.  A cursor converts from its End, for an
// adapter that keeps the end of its inner stage as a cursor.  A caller makes
// an End with no position, and no caller makes one from a pointer.
using ReverseEnd = decltype(std::declval<View<int>>().reverse().end());
using WindowEnd = decltype(std::declval<View<int>>().windows<2>().end());
using ChunkEnd = decltype(std::declval<View<int>>().chunks<2>().end());
static_assert(std::is_same_v<decltype(std::declval<View<int>>().reverse().begin()), detail::ReverseCursor<int>>);
static_assert(!std::is_same_v<ReverseEnd, detail::ReverseCursor<int>> && !std::is_same_v<WindowEnd, ChunkEnd>);
static_assert(!ReadsCursor<ReverseEnd> && !StepsCursor<ReverseEnd>);
static_assert(!ReadsCursor<WindowEnd> && !StepsCursor<WindowEnd>);
static_assert(!ReadsCursor<ChunkEnd> && !StepsCursor<ChunkEnd>);
static_assert(ComparesCursors<detail::ReverseCursor<int>, ReverseEnd>);
static_assert(ComparesCursors<ReverseEnd, detail::ReverseCursor<int>>);
static_assert(ComparesCursors<detail::ChunkCursor<int, 2>, ChunkEnd>);
static_assert(!ComparesCursors<ReverseEnd, ReverseEnd>);
static_assert(!ComparesCursors<detail::ReverseCursor<int>, WindowEnd>);
static_assert(!ComparesCursors<detail::WindowCursor<int, 2>, ChunkEnd>);
static_assert(sizeof(ReverseEnd) == sizeof(void*) && sizeof(WindowEnd) == sizeof(void*));
static_assert(!std::is_trivially_copyable_v<ReverseEnd> && std::is_trivially_copy_constructible_v<ReverseEnd>);
static_assert(std::is_convertible_v<ReverseEnd, detail::ReverseCursor<int>>);
static_assert(std::is_convertible_v<WindowEnd, detail::WindowCursor<int, 2>>);
static_assert(std::is_convertible_v<ChunkEnd, detail::ChunkCursor<int, 2>>);
static_assert(!std::is_convertible_v<WindowEnd, detail::ChunkCursor<int, 2>>);
static_assert(!std::is_convertible_v<detail::ReverseCursor<int>, ReverseEnd>);
static_assert(std::is_default_constructible_v<ReverseEnd>);
static_assert(!std::is_constructible_v<ReverseEnd, int*>);
static_assert(!std::is_constructible_v<detail::ReverseCursor<int>, int*>);

// A loop with a named cursor tests the end of its walk one time for each
// step, and the count of its steps is the count of the walk.  A cursor from
// an End that a caller makes is at its own end, and a cursor from the End of
// a walk is equal to the cursor that the steps of the loop give.
[[nodiscard]] consteval int count_steps_to_the_end() noexcept {
    FixedArray<int, 5> const values{1, 2, 3, 4, 5};
    int steps = 0;
    auto const reversed = values.reverse();
    for (auto cursor = reversed.begin(); cursor != reversed.end(); ++cursor) {
        ++steps;
    }
    auto const runs = values.windows<2>();
    for (auto cursor = runs.begin(); !(runs.end() == cursor); ++cursor) {
        ++steps;
    }
    auto const chunks = values.chunks<2>();
    for (auto cursor = chunks.begin(); cursor != chunks.end(); ++cursor) {
        ++steps;
    }
    auto const pairs = values.enumerate();
    for (auto cursor = pairs.begin(); cursor != pairs.end(); ++cursor) {
        ++steps;
    }
    return steps;
}
static_assert(count_steps_to_the_end() == 5 + 4 + 2 + 5);

[[nodiscard]] consteval bool end_cursors_are_at_their_end() noexcept {
    FixedArray<int, 3> const values{1, 2, 3};
    auto const reversed = values.reverse();
    decltype(reversed.end()) const made{};
    decltype(reversed.begin()) const from_made{made};
    decltype(reversed.begin()) const from_walk{reversed.end()};
    auto stepped = reversed.begin();
    ++stepped;
    ++stepped;
    ++stepped;
    auto const pairs = values.enumerate();
    decltype(pairs.end()) const made_pair_end{};
    decltype(pairs.begin()) const pair_from_made{made_pair_end};
    return from_made == made && from_made == reversed.end() && from_walk == reversed.end() && from_walk == stepped
        && !(reversed.begin() == reversed.end()) && pair_from_made == made_pair_end && pair_from_made == pairs.end()
        && !(pairs.begin() == pairs.end());
}
static_assert(end_cursors_are_at_their_end());

// A read and a step of a cursor from an End that a caller makes call the
// fatal exit, so neither is a constant expression.  With no read and no step,
// each function is one.  The rule owners refuses an End that a caller
// outside the base makes, so only this check file makes one.
[[nodiscard]] consteval int read_made_end(int reads) noexcept {
    decltype(std::declval<View<int const>>().reverse().end()) const made{};
    detail::ReverseCursor<int const> const cursor{made};
    return reads == 0 ? 0 : *cursor;
}
[[nodiscard]] consteval int step_made_end(int steps) noexcept {
    decltype(std::declval<View<int const>>().chunks<2>().end()) const made{};
    detail::ChunkCursor<int const, 2> cursor{made};
    for (int step = 0; step < steps; ++step) {
        ++cursor;
    }
    return steps;
}
template <int Reads>
concept ReadsMadeEnd = requires { typename std::integral_constant<int, read_made_end(Reads)>; };
template <int Steps>
concept StepsMadeEnd = requires { typename std::integral_constant<int, step_made_end(Steps)>; };
static_assert(ReadsMadeEnd<0> && !ReadsMadeEnd<1>);
static_assert(StepsMadeEnd<0> && !StepsMadeEnd<1>);

// A read at the end of each stage calls the fatal exit of the core, which is
// not a constant expression.  A read before the end is one.
[[nodiscard]] consteval int read_window_after_steps(int steps) noexcept {
    FixedArray<int, 3> const values{7, 8, 9};
    auto cursor = values.windows<2>().begin();
    for (int step = 0; step < steps; ++step) {
        ++cursor;
    }
    return (*cursor).at(index<1>());
}
[[nodiscard]] consteval int read_chunk_after_steps(int steps) noexcept {
    FixedArray<int, 5> const values{1, 2, 3, 4, 5};
    auto cursor = values.chunks<2>().begin();
    for (int step = 0; step < steps; ++step) {
        ++cursor;
    }
    return (*cursor).at(index<0>());
}
[[nodiscard]] consteval int read_pair_after_steps(int steps) noexcept {
    FixedArray<int, 2> const values{5, 6};
    auto const walk = values.enumerate();
    auto cursor = walk.begin();
    for (int step = 0; step < steps; ++step) {
        ++cursor;
    }
    auto const [position, element] = *cursor;
    return *element * 10 + static_cast<int>(position.raw());
}
template <int Steps>
concept ReadsInsideWindows = requires { typename std::integral_constant<int, read_window_after_steps(Steps)>; };
template <int Steps>
concept ReadsInsideChunks = requires { typename std::integral_constant<int, read_chunk_after_steps(Steps)>; };
template <int Steps>
concept ReadsInsideEnumerate = requires { typename std::integral_constant<int, read_pair_after_steps(Steps)>; };
static_assert(ReadsInsideWindows<1> && !ReadsInsideWindows<2> && !ReadsInsideWindows<3>);
static_assert(read_window_after_steps(0) == 8 && read_window_after_steps(1) == 9);
static_assert(ReadsInsideChunks<1> && !ReadsInsideChunks<2> && !ReadsInsideChunks<3>);
static_assert(read_chunk_after_steps(0) == 1 && read_chunk_after_steps(1) == 3);
static_assert(ReadsInsideEnumerate<1> && !ReadsInsideEnumerate<2> && !ReadsInsideEnumerate<3>);
static_assert(read_pair_after_steps(0) == 50 && read_pair_after_steps(1) == 61);

// ── The position of a run inside a run ───────────────────────────────

// offset_of takes two Views of one element type, with or without a const
// and of each extent, and gives an Option of a position.  The element form
// takes an element of the first View as an lvalue.  The fixtures
// neg_core_offset_of_different_elements, neg_core_offset_of_pointer and
// neg_core_offset_of_temporary show the refusals of two element types, of
// two pointers and of a temporary, which is no element of a View.
static_assert(std::is_same_v<decltype(offset_of(std::declval<View<int>>(), std::declval<View<int const, 4>>())),
                             Option<std::size_t>>);
static_assert(
    std::is_same_v<decltype(offset_of(std::declval<View<int const>>(), std::declval<int&>())), Option<std::size_t>>);

// classify_overlap takes two Views of one element type, with or without a
// const and of each extent, and gives a RunOverlap of one byte, the answer
// type of the plan of foundation/core/Pointwise.h too.  Two Views of two
// element types name no common position, so the query refuses them, and
// shares_bytes compares their bytes.
template <class Left, class Right>
constexpr bool classify_overlap_accepts = requires(Left left, Right right) { classify_overlap(left, right); };
static_assert(std::is_same_v<decltype(classify_overlap(std::declval<View<int>>(), std::declval<View<int const, 4>>())),
                             RunOverlap>);
static_assert(sizeof(RunOverlap) == 1);
static_assert(classify_overlap_accepts<View<int const, 4>, View<int>>);
static_assert(!classify_overlap_accepts<View<int>, View<long>>);
static_assert(
    std::is_same_v<decltype(shares_bytes(std::declval<View<int>>(), std::declval<View<long const, 4>>())), bool>);

// ── The unique view ───────────────────────────────────────────────────

// A ViewMut holds a pointer and a count.  It does not copy, and its end is
// trivial.  Its moves empty the source, so no move is trivial, and
// std::bit_cast builds none.  Only a frame door builds one: no constructor
// takes a pointer, a count or a View with no key.  Its View and its Refs read
// the run, also from a ViewMut that is not const, and the loop over a ViewMut
// that is not const writes it.
struct UniqueBrand final {};

// A frame and a walk of chunks lend no element that can keep a borrow of a local
// of the body (LentElement of foundation/core/CaptureStore.h).
struct KeepsNote final {
    View<int const> note{};
};
struct TakesEach final {
    constexpr void operator()(auto...) const noexcept {}
};
static_assert(FrameCallable<TakesEach, int, UniqueBrand> && !FrameCallable<TakesEach, KeepsNote, UniqueBrand>);
static_assert(ChunkBody<TakesEach, int, UniqueBrand, 2> && !ChunkBody<TakesEach, KeepsNote, UniqueBrand, 2>);
static_assert(ChunkPairMutBody<TakesEach, int, UniqueBrand, int, 2>);
static_assert(!ChunkPairMutBody<TakesEach, KeepsNote, UniqueBrand, int, 2>);
static_assert(sizeof(ViewMut<int, UniqueBrand>) == 2 * sizeof(void*));
// The count of a fixed extent is a constant here too, as for a View.
[[nodiscard]] constexpr std::size_t read_fixed_count(ViewMut<int, UniqueBrand, 4> const run) noexcept {
    constexpr std::size_t kCount = run.size();
    return kCount;
}
static_assert(noexcept(read_fixed_count(std::declval<ViewMut<int, UniqueBrand, 4>>())));
static_assert(!std::is_copy_constructible_v<ViewMut<int, UniqueBrand>>);
static_assert(std::is_nothrow_move_constructible_v<ViewMut<int, UniqueBrand>>);
static_assert(std::is_nothrow_move_assignable_v<ViewMut<int, UniqueBrand>>);
static_assert(!std::is_trivially_move_constructible_v<ViewMut<int, UniqueBrand>>);
static_assert(!std::is_trivially_move_assignable_v<ViewMut<int, UniqueBrand>>);
static_assert(std::is_trivially_destructible_v<ViewMut<int, UniqueBrand>>);
static_assert(!std::is_trivially_copyable_v<ViewMut<int, UniqueBrand>>);
static_assert(!std::is_constructible_v<ViewMut<int, UniqueBrand>, int*, std::size_t>);
static_assert(!std::is_constructible_v<ViewMut<int, UniqueBrand>, View<int>>);
static_assert(std::is_same_v<decltype(*std::declval<ViewMut<int, UniqueBrand>&>().begin()), int&>);
static_assert(std::is_same_v<decltype(*std::declval<ViewMut<int, UniqueBrand> const&>().begin()), int const&>);
static_assert(
    std::is_same_v<decltype(std::declval<ViewMut<int, UniqueBrand>&>().get(0)), Option<Ref<int const, UniqueBrand>>>);
static_assert(std::is_same_v<decltype(std::declval<ViewMut<int, UniqueBrand> const&>().get(0)),
                             Option<Ref<int const, UniqueBrand>>>);
static_assert(std::is_same_v<decltype(std::declval<ViewMut<int, UniqueBrand>&>().view()), View<int const>>);
static_assert(std::is_same_v<decltype(std::declval<ViewMut<int, UniqueBrand> const&>().view()), View<int const>>);

// A ViewMut of a fixed extent holds a pointer alone, its moves empty the
// source too, and its View has the fixed extent.  It converts to the
// ViewMut of a dynamic extent when it moves in, and no conversion gives a
// fixed extent.  A split takes its ViewMut by move and gives parts of the
// brand of the parent: two parts of a dynamic extent in an Option, two parts
// of fixed extents, or a range of chunks that does not copy.  The fixtures
// neg_core_view_mut_split_of_named and neg_core_view_mut_split_of_const show
// the refusals of a named and of a const ViewMut.
static_assert(sizeof(ViewMut<int, UniqueBrand, 4>) == sizeof(void*));
static_assert(!std::is_copy_constructible_v<ViewMut<int, UniqueBrand, 4>>);
static_assert(std::is_nothrow_move_constructible_v<ViewMut<int, UniqueBrand, 4>>);
static_assert(!std::is_trivially_move_constructible_v<ViewMut<int, UniqueBrand, 4>>);
static_assert(!std::is_trivially_move_assignable_v<ViewMut<int, UniqueBrand, 4>>);
static_assert(std::is_same_v<decltype(std::declval<ViewMut<int, UniqueBrand, 4>&>().view()), View<int const, 4>>);
static_assert(std::is_convertible_v<ViewMut<int, UniqueBrand, 4>&&, ViewMut<int, UniqueBrand>>);
static_assert(!std::is_constructible_v<ViewMut<int, UniqueBrand>, ViewMut<int, UniqueBrand, 4>&>);
static_assert(!std::is_constructible_v<ViewMut<int, UniqueBrand, 4>, ViewMut<int, UniqueBrand>&&>);
static_assert(std::is_same_v<decltype(split_at(std::declval<ViewMut<int, UniqueBrand, 4>>(), 1)),
                             Option<::foundation::core::Record<ViewMut<int, UniqueBrand>, ViewMut<int, UniqueBrand>>>>);
static_assert(std::is_same_v<decltype(split_at<1>(std::declval<ViewMut<int, UniqueBrand, 4>>())),
                             ::foundation::core::Record<ViewMut<int, UniqueBrand, 1>, ViewMut<int, UniqueBrand, 3>>>);
static_assert(std::is_same_v<decltype(split_chunks(std::declval<ViewMut<int, UniqueBrand>>(), 2)),
                             ViewMutChunks<int, UniqueBrand>>);
static_assert(std::is_same_v<decltype(std::declval<ViewMutChunks<int, UniqueBrand>&>().next()),
                             Option<ViewMut<int, UniqueBrand>>>);
static_assert(!std::is_copy_constructible_v<ViewMutChunks<int, UniqueBrand>>);
static_assert(!std::is_trivially_move_constructible_v<ViewMutChunks<int, UniqueBrand>>
              && !std::is_trivially_move_assignable_v<ViewMutChunks<int, UniqueBrand>>);

// swap_at exchanges two elements of the run of a ViewMut, which it borrows by
// its name.  A fixed extent takes two proven indexes and gives nothing,
// because it cannot fail.  A dynamic extent takes two offsets and gives a
// Result.  No form takes a plain number, a const ViewMut and a temporary one
// exchange nothing, and an element that does not move has no swap_at.
template <class Run, class First, class Second>
constexpr bool swaps_with =
    requires(Run&& run, First first, Second second) { swap_at(static_cast<Run&&>(run), first, second); };
static_assert(swaps_with<ViewMut<int, UniqueBrand, 4>&, Index<4>, Index<4>>);
static_assert(swaps_with<ViewMut<int, UniqueBrand, 4>&, StaticIndex<0>, Index<2>>,
              "a constant index and an index of a smaller count convert");
static_assert(!swaps_with<ViewMut<int, UniqueBrand, 4>&, Index<8>, Index<4>>);
static_assert(!swaps_with<ViewMut<int, UniqueBrand, 4>&, StaticIndex<4>, Index<4>>);
static_assert(!swaps_with<ViewMut<int, UniqueBrand, 4>&, std::size_t, std::size_t>);
static_assert(!swaps_with<ViewMut<int, UniqueBrand, 4>&, ElementCount, ElementCount>,
              "a fixed extent refuses an offset that no type proves");
static_assert(!swaps_with<ViewMut<int, UniqueBrand, 4> const&, Index<4>, Index<4>>);
static_assert(!swaps_with<ViewMut<int, UniqueBrand, 4>&&, Index<4>, Index<4>>);
static_assert(swaps_with<ViewMut<int, UniqueBrand>&, ElementCount, ElementCount>);
static_assert(!swaps_with<ViewMut<int, UniqueBrand>&, std::size_t, std::size_t>);
static_assert(!swaps_with<ViewMut<int, UniqueBrand>&, Index<4>, Index<4>>);
static_assert(!swaps_with<ViewMut<int, UniqueBrand> const&, ElementCount, ElementCount>);
static_assert(!swaps_with<ViewMut<int, UniqueBrand>&&, ElementCount, ElementCount>);
static_assert(!swaps_with<ViewMut<NotCopyable, UniqueBrand>&, ElementCount, ElementCount>);
static_assert(!swaps_with<ViewMut<NotCopyable, UniqueBrand, 4>&, Index<4>, Index<4>>);
static_assert(std::is_void_v<decltype(swap_at(std::declval<ViewMut<int, UniqueBrand, 4>&>(), index<0>(), index<3>()))>);
static_assert(
    std::is_same_v<decltype(swap_at(std::declval<ViewMut<int, UniqueBrand>&>(), ElementCount{0}, ElementCount{1})),
                   Result<Unit, LengthMismatch>>);
static_assert(noexcept(swap_at(std::declval<ViewMut<int, UniqueBrand, 4>&>(), index<0>(), index<3>())));
static_assert(noexcept(swap_at(std::declval<ViewMut<int, UniqueBrand>&>(), ElementCount{0}, ElementCount{1})));

// The two forms in a constant evaluation, over the run of a new array.
consteval bool swap_exchanges_two_elements() {
    FixedArray<int, 4> const proven = build_fixed_array<int, 4>([](auto run) noexcept {
        std::size_t position = 0;
        for (int& element : run) {
            element = position == 0 ? 5 : position == 3 ? 8 : 0;
            ++position;
        }
        swap_at(run, index<0>(), index<3>());
        swap_at(run, index<1>(), index<1>());
    });
    bool is_refused = false;
    FixedArray<int, 4> const checked = build_fixed_array<int, 4>([&is_refused](auto run) noexcept {
        ViewMut<int, typename decltype(run)::brand_type> dynamic{std::move(run)};
        std::size_t position = 0;
        for (int& element : dynamic) {
            element = position == 1 ? 6 : 0;
            ++position;
        }
        swap_at(dynamic, ElementCount{1}, ElementCount{2}).expect("the two offsets are below the count");
        is_refused = swap_at(dynamic, ElementCount{0}, ElementCount{4}).is_err()
                  && swap_at(dynamic, ElementCount{4}, ElementCount{0}).is_err();
    });
    return proven == (FixedArray<int, 4>{8, 0, 0, 5}) && checked == (FixedArray<int, 4>{0, 0, 6, 0}) && is_refused;
}
static_assert(swap_exchanges_two_elements());

// copy_within takes the ViewMut by its name, the offset of the source, the
// count and the offset of the target, each with a type of its own, and gives
// a Result.  A call with two arguments in the other order, or with plain
// numbers, does not compile.  A const ViewMut and a temporary one copy
// nothing, and an element that a byte copy does not write has no copy_within.
static_assert(sizeof(CopySource) == sizeof(std::size_t) && sizeof(CopyTarget) == sizeof(std::size_t));
static_assert(!std::is_same_v<CopySource, CopyTarget>);
template <class Run, class First, class Second, class Third>
constexpr bool copies_within_with = requires(Run&& run, First first, Second second, Third third) {
    copy_within(static_cast<Run&&>(run), first, second, third);
};
static_assert(copies_within_with<ViewMut<int, UniqueBrand>&, CopySource, ElementCount, CopyTarget>);
static_assert(copies_within_with<ViewMut<int, UniqueBrand, 4>&, CopySource, ElementCount, CopyTarget>);
static_assert(!copies_within_with<ViewMut<int, UniqueBrand>&, CopyTarget, ElementCount, CopySource>);
static_assert(!copies_within_with<ViewMut<int, UniqueBrand>&, CopySource, CopyTarget, ElementCount>);
static_assert(!copies_within_with<ViewMut<int, UniqueBrand>&, ElementCount, CopySource, CopyTarget>);
static_assert(!copies_within_with<ViewMut<int, UniqueBrand>&, ElementCount, ElementCount, ElementCount>);
static_assert(!copies_within_with<ViewMut<int, UniqueBrand>&, std::size_t, std::size_t, std::size_t>);
static_assert(!copies_within_with<ViewMut<int, UniqueBrand>&, CopySource, std::size_t, CopyTarget>);
static_assert(!copies_within_with<ViewMut<int, UniqueBrand> const&, CopySource, ElementCount, CopyTarget>);
static_assert(!copies_within_with<ViewMut<int, UniqueBrand>&&, CopySource, ElementCount, CopyTarget>);
static_assert(!copies_within_with<ViewMut<NotCopyable, UniqueBrand>&, CopySource, ElementCount, CopyTarget>);
static_assert(
    std::is_same_v<decltype(copy_within(std::declval<ViewMut<int, UniqueBrand>&>(), CopySource{ElementCount{0}},
                                        ElementCount{1}, CopyTarget{ElementCount{0}})),
                   Result<Unit, LengthMismatch>>);
static_assert(noexcept(copy_within(std::declval<ViewMut<int, UniqueBrand>&>(), CopySource{ElementCount{0}},
                                   ElementCount{1}, CopyTarget{ElementCount{0}})));

// The doors of a kernel.  A ViewMut and a View are inputs, and only a ViewMut
// of a different brand proves that its run does not overlap the output.  An
// op holds no state.  A copy and write_each give a Result of the counts.
struct OtherBrand final {};
struct PlusOne final {
    int operator()(int const& value) const noexcept { return value + 1; }
};
static_assert(KernelInput<ViewMut<int, UniqueBrand>> && KernelInput<View<int const>> && KernelInput<View<int, 4>>);
static_assert(!KernelInput<int*> && !KernelInput<FixedArray<int, 4>> && !KernelInput<TextView>);
static_assert(DisjointInput<ViewMut<int, OtherBrand>, UniqueBrand>);
static_assert(!DisjointInput<ViewMut<int, UniqueBrand>, UniqueBrand> && !DisjointInput<View<int const>, UniqueBrand>);
static_assert(KernelOp<PlusOne, int, ViewMut<int, OtherBrand>> && KernelOp<PlusOne, int, View<int const>>);
static_assert(!KernelOp<PlusOne, int, int*>);

// The restrict loop needs inputs of other brands whose elements hold no
// borrow, and an output whose element holds none.  An element that is a View
// could name the run of the output, so it takes the loop of plain pointers.
static_assert(RestrictKernel<int, UniqueBrand, ViewMut<int, OtherBrand>, ViewMut<long, OtherBrand>>);
static_assert(RestrictKernel<int, UniqueBrand>);
static_assert(!RestrictKernel<int, UniqueBrand, ViewMut<int, UniqueBrand>>);
static_assert(!RestrictKernel<int, UniqueBrand, View<int const>>);
static_assert(!RestrictKernel<int, UniqueBrand, ViewMut<View<int>, OtherBrand>>);
static_assert(!RestrictKernel<View<int>, UniqueBrand, ViewMut<int, OtherBrand>>);
static_assert(std::is_same_v<decltype(copy(std::declval<ViewMut<int, UniqueBrand>>(),
                                           std::declval<ViewMut<int, OtherBrand> const&>())),
                             Result<Unit, LengthMismatch>>);
static_assert(std::is_same_v<decltype(copy(std::declval<ViewMut<int, UniqueBrand>>(), std::declval<View<int>>())),
                             Result<Unit, LengthMismatch>>);
// Two frames of one fixed extent give the copy that cannot fail.
static_assert(std::is_void_v<decltype(copy(std::declval<ViewMut<int, UniqueBrand, 4>>(),
                                           std::declval<ViewMut<int, OtherBrand, 4> const&>()))>);
static_assert(std::is_same_v<decltype(copy(std::declval<ViewMut<int, UniqueBrand, 4>>(),
                                           std::declval<ViewMut<int, OtherBrand> const&>())),
                             Result<Unit, LengthMismatch>>);

// Two brands take each store fact, and one brand and a View take none.
template <class Dst, class Src, class Fact>
constexpr bool copy_takes_fact = requires(Dst dst, Src const& src, Fact fact) { copy(std::move(dst), src, fact); };
using PastCaches = StoreFact<::foundation::os::StoreClass::past_caches>;
using ThroughCaches = StoreFact<::foundation::os::StoreClass::through_caches>;
static_assert(copy_takes_fact<ViewMut<int, UniqueBrand>, ViewMut<int, OtherBrand>, PastCaches>);
static_assert(copy_takes_fact<ViewMut<int, UniqueBrand, 4>, ViewMut<int, OtherBrand, 4>, PastCaches>);
static_assert(copy_takes_fact<ViewMut<int, UniqueBrand>, ViewMut<int, OtherBrand, 4>, ThroughCaches>);
static_assert(!copy_takes_fact<ViewMut<int, UniqueBrand>, ViewMut<int, UniqueBrand>, PastCaches>);
static_assert(!copy_takes_fact<ViewMut<int, UniqueBrand>, ViewMut<int, UniqueBrand>, ThroughCaches>);
static_assert(!copy_takes_fact<ViewMut<int, UniqueBrand, 4>, ViewMut<int, UniqueBrand, 4>, ThroughCaches>);
static_assert(!copy_takes_fact<ViewMut<int, UniqueBrand>, View<int const>, PastCaches>);
static_assert(!copy_takes_fact<ViewMut<int, UniqueBrand, 4>, View<int const, 4>, ThroughCaches>);
static_assert(!copy_takes_fact<View<int>, View<int const>, PastCaches>);
static_assert(!copy_takes_fact<ViewMut<int, UniqueBrand>, ViewMut<int, OtherBrand>, bool>);

// A copy runs in a constant evaluation: of a View into a frame, with a fixed
// extent and with a count, and of two windows of one run that overlap, in each
// direction.
[[nodiscard]] consteval bool copies_at_compile_time() {
    FixedArray<int, 4> const source{1, 2, 3, 4};
    FixedArray<int, 4> const fixed =
        build_fixed_array<int, 4>([&source](auto out) noexcept { copy(std::move(out), source.view()); });
    FixedArray<int, 4> const counted = build_fixed_array<int, 4>(
        [&source](auto out) noexcept { copy(std::move(out), View<int const>{source.view()}).expect("four elements"); });
    FixedArray<int, 4> const up = build_fixed_array<int, 4>([&source](auto out) noexcept {
        out = reborrow(std::move(out), [&source](auto lent) noexcept { copy(std::move(lent), source.view()); });
        View<int const> const whole{out.view()};
        copy(take_window(std::move(out), 1, 3).expect("three elements"), whole.window(0, 3).expect("three elements"))
            .expect("one count");
    });
    FixedArray<int, 4> const down = build_fixed_array<int, 4>([&source](auto out) noexcept {
        out = reborrow(std::move(out), [&source](auto lent) noexcept { copy(std::move(lent), source.view()); });
        View<int const> const whole{out.view()};
        copy(take_window<3>(std::move(out), 0).expect("three elements"), whole.window<3>(1).expect("three elements"));
    });
    return fixed == source && counted == source && up == FixedArray<int, 4>{1, 1, 2, 3}
        && down == FixedArray<int, 4>{2, 3, 4, 4};
}
static_assert(copies_at_compile_time());
static_assert(std::is_same_v<decltype(write_each(std::declval<ViewMut<int, UniqueBrand>>(), PlusOne{},
                                                 std::declval<ViewMut<int, OtherBrand> const&>())),
                             Result<Unit, LengthMismatch>>);

// update_each gives op the element of its output as the first input.
struct PlusOld final {
    int operator()(int const& old, int const& value) const noexcept { return old + value; }
};
static_assert(std::is_same_v<decltype(update_each(std::declval<ViewMut<int, UniqueBrand>>(), PlusOld{},
                                                  std::declval<View<int const> const&>())),
                             Result<Unit, LengthMismatch>>);
static_assert(std::is_same_v<decltype(update_each(std::declval<ViewMut<int, UniqueBrand>>(), PlusOne{})),
                             Result<Unit, LengthMismatch>>);

// ── The closed surface ────────────────────────────────────────────────

// The family list of plan section 11.4, with the names of the headers of
// the family that are on main: element_type, extent, is_empty, first, last,
// contains and suffix_after of a View, capacity of an owner, copy_prefix_at of
// an array of a fixed count, raw, check and mask of an Index, rest of the
// chunks,
// prefix, suffix and window_at of a View of a fixed extent, is_at_end and remaining of a
// cursor that a holder keeps between two calls, get_mut of a ViewMut, the
// writer of one element, and move_to_back_if of a FixedList, the order of use
// of a cache.  The niche of a View, of a TextView and of an Index is the
// protocol of the Choice family, and its check reads it.
inline constexpr TextView region_names{
    "View ViewMut Index StaticIndex IndexRange BrandedIndex TextView CText FixedText GrowText HeapText FixedArray "
    "FixedList HeapArray HeapRing RingView FixedTable HeapTable Full Held LengthMismatch dynamic_extent "
    "element_type brand_type extent capacity is_empty first last contains window split_at swap_at copy_within "
    "CopySource CopyTarget prefix prefix_up_to suffix suffix_after window_at get_mut swap indices index parallel "
    "check mask raw rest take take_first take_last expect_empty clear with_view with_element with_mut build_at "
    "append_self try_append freeze is_at_end remaining set exchange update insert remove drain move_to_back_if fill "
    "copy_from copy_window copy_prefix_at next_cyclic prev_cyclic Ranged lo hi constant narrow End"};

// The brand that the check of a branded type names.  A program gets each
// brand from mint_branded_scope.
struct SurfaceBrand final {};

// Each type of the family gives only the shared verbs, the language
// protocols and the names of the list.
CRUCIBLE_CLOSED_SURFACE(region_names, View<int>);
CRUCIBLE_CLOSED_SURFACE(region_names, View<int const, 4>);
CRUCIBLE_CLOSED_SURFACE(region_names, TextView);
CRUCIBLE_CLOSED_SURFACE(region_names, CText);
CRUCIBLE_CLOSED_SURFACE(region_names, FixedText<8>);
CRUCIBLE_CLOSED_SURFACE(region_names, Index<4>);
CRUCIBLE_CLOSED_SURFACE(region_names, Index<0x100000000ull>);
CRUCIBLE_CLOSED_SURFACE(region_names, StaticIndex<2>);
CRUCIBLE_CLOSED_SURFACE(region_names, Ranged<0, 7>);
CRUCIBLE_CLOSED_SURFACE(region_names, Ranged<-4, 4>);
CRUCIBLE_CLOSED_SURFACE(region_names, IndexRange<4>);
CRUCIBLE_CLOSED_SURFACE(region_names, FixedArray<int, 4>);
CRUCIBLE_CLOSED_SURFACE(region_names, FixedArray<Record, 1>);
CRUCIBLE_CLOSED_SURFACE(region_names, HeapArray<int>);
CRUCIBLE_CLOSED_SURFACE(region_names, HeapArray<std::uint8_t, Alloc, 64>);
CRUCIBLE_CLOSED_SURFACE(region_names, FixedList<int, 4>);
CRUCIBLE_CLOSED_SURFACE(region_names, FixedList<Record, 2>);
CRUCIBLE_CLOSED_SURFACE(region_names, Full<int>);
CRUCIBLE_CLOSED_SURFACE(region_names, GrowText);
CRUCIBLE_CLOSED_SURFACE(region_names, HeapText);
CRUCIBLE_CLOSED_SURFACE(region_names, BrandedIndex<SurfaceBrand>);
CRUCIBLE_CLOSED_SURFACE(region_names, BrandedView<int, SurfaceBrand>);
CRUCIBLE_CLOSED_SURFACE(region_names, ViewMut<int, SurfaceBrand>);
CRUCIBLE_CLOSED_SURFACE(region_names, LengthMismatch);

// The cursors of the loops take the cursor protocol, and no other type of
// the family takes a dereference.
CRUCIBLE_CLOSED_SURFACE(region_names, ViewCursor<int>, CursorProtocol);
CRUCIBLE_CLOSED_SURFACE(region_names, ViewCursor<char const>, CursorProtocol);
CRUCIBLE_CLOSED_SURFACE(region_names, IndexCursor<4>, CursorProtocol);
CRUCIBLE_CLOSED_SURFACE(region_names, detail::ReverseCursor<int>, CursorProtocol);
CRUCIBLE_CLOSED_SURFACE(region_names, detail::WindowCursor<int, 2>, CursorProtocol);
CRUCIBLE_CLOSED_SURFACE(region_names, detail::ChunkCursor<int const, 3>, CursorProtocol);
static_assert(!closed_surface<ViewCursor<int>>(region_names).is_closed());
static_assert(!closed_surface<IndexCursor<4>>(region_names).is_closed());

// A View refers to its elements (the transfer).  A View of const elements
// moves to another thread and two threads read it.  A View of elements that
// are not const gives T& from a const View, so it holds neither property for
// a plain int.
static_assert(::foundation::transfer::Sendable<View<int const>> && ::foundation::transfer::Shareable<View<int const>>);
static_assert(::foundation::transfer::Sendable<View<int const, 4>>);
static_assert(!::foundation::transfer::Sendable<View<int>> && !::foundation::transfer::Shareable<View<int>>);
static_assert(::foundation::transfer::Sendable<View<int const> const&>);

// foreign_first gives the address of the first element of a view, and a view
// of const elements gives a pointer to const.
consteval bool gives_the_first_address() {
    FixedArray<int, 3> values{};
    View<int const, 3> const read = static_cast<FixedArray<int, 3> const&>(values).view();
    return foreign_first(values.view()) == &values.view().at(index<0>()) && foreign_first(read) == &read.at(index<0>());
}
static_assert(gives_the_first_address());
static_assert(std::is_same_v<decltype(foreign_first(std::declval<View<int const>>())), int const*>);

// mint_foreign_c_text finds the zero of a C text with a read of at most bound
// + 1 characters: a text before the bound and a zero at the bound give the
// text, an empty text gives an empty text, a null pointer gives none, and a
// text with no zero up to the bound gives past_bound.
consteval bool holds_text(ForeignCText const& read, TextView expected) {
    return read.is_ok_and([expected](Option<ForeignText> const& text) {
        return text.is_some_and([expected](ForeignText const& found) { return found.characters() == expected; });
    });
}
consteval bool holds_no_text(ForeignCText const& read) {
    return read.is_ok_and([](Option<ForeignText> const& text) { return text.is_none(); });
}
consteval bool is_past_the_bound(ForeignCText const& read) {
    return read.is_err_and([](ForeignCTextRefusal refusal) { return refusal == ForeignCTextRefusal::past_bound; });
}
static_assert(holds_text(mint_foreign_c_text("path", ElementCount{8}), TextView{"path"}));
static_assert(holds_text(mint_foreign_c_text("path", ElementCount{4}), TextView{"path"}));
static_assert(holds_text(mint_foreign_c_text("", ElementCount{0}), TextView{}));
static_assert(holds_no_text(mint_foreign_c_text(nullptr, ElementCount{4})));
static_assert(is_past_the_bound(mint_foreign_c_text("path", ElementCount{3})));
static_assert(is_past_the_bound(mint_foreign_c_text("path", ElementCount{0})));
static_assert(std::is_same_v<decltype(mint_foreign_c_text(nullptr, ElementCount{0})),
                             Result<Option<ForeignText>, ForeignCTextRefusal>>);

// The walks of the parts of a ViewMut give the rest of the run back to the
// caller as its one writer, so each refuses a body that can store a borrow
// outside the walk, such as a body with a reference to an Option of a View,
// and admits the same body with a reference to a count (StoresNoBorrowOutside
// of foundation/core/CaptureStore.h).
template <class Kept>
struct KeepsPartByReference final {
    Kept& kept;
    void operator()(ViewMut<int, UniqueBrand, 4> /*part*/) const noexcept {}
    void operator()(ViewMut<int, UniqueBrand, 4> /*part*/, View<int const, 4> /*other*/) const noexcept {}
};
using KeptView = Option<View<int const>>;
static_assert(!ChunkBody<KeepsPartByReference<KeptView>, int, UniqueBrand, 4>);
static_assert(ChunkBody<KeepsPartByReference<int>, int, UniqueBrand, 4>);
static_assert(!ChunkPairMutBody<KeepsPartByReference<KeptView>, int, UniqueBrand, int const, 4>);
static_assert(ChunkPairMutBody<KeepsPartByReference<int>, int, UniqueBrand, int const, 4>);

// zeroize_range takes a View of unsigned char or of std::byte, of a dynamic or
// a fixed extent.  A View of const bytes and a View of wider elements do not
// match.
template <class Bytes>
concept clears_range = requires(Bytes bytes) { ::foundation::core::zeroize_range(bytes); };
static_assert(clears_range<View<std::uint8_t>> && clears_range<View<std::byte>>);
static_assert(clears_range<View<std::uint8_t, 4>> && clears_range<View<std::byte, 16>>);
static_assert(!clears_range<View<std::uint8_t const>> && !clears_range<View<std::byte const, 4>>);
static_assert(!clears_range<View<std::uint16_t>> && !clears_range<View<char>>);

// A constant evaluation writes zero to each byte of the run of a build.
[[nodiscard]] consteval bool clears_in_a_constant_evaluation() {
    FixedArray<std::uint8_t, 8> const bytes = build_fixed_array<std::uint8_t, 8>([](auto run) noexcept {
        for (std::uint8_t& byte : run) {
            byte = std::uint8_t{0x5A};
        }
        ::foundation::core::zeroize_range(std::move(run));
    });
    for (std::uint8_t const byte : bytes.view()) {
        if (byte != 0) return false;
    }
    return true;
}
static_assert(clears_in_a_constant_evaluation());

}  // namespace detail::region_checks

}  // namespace foundation::core
