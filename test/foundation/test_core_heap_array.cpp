// Tests of foundation/core/Array.h: HeapArray, its five mints, and the try
// forms of the four mints that take a count.  The model of a count and a fill
// runs as a property of fixy/check/Property.h, which shrinks a failure to a
// small count.

#include <foundation/core/Array.h>

#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>

#include "limited_child.h"
#include "property_main.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::ElementCount;
using ::foundation::core::HeapArray;
using ::foundation::core::mint_heap_array;
using ::foundation::core::mint_heap_array_copy;
using ::foundation::core::mint_heap_array_with;
using ::foundation::core::mint_heap_array_written;
using ::foundation::core::mint_heap_array_zeroed;
using ::foundation::core::try_mint_heap_array;
using ::foundation::core::try_mint_heap_array_with;
using ::foundation::core::try_mint_heap_array_written;
using ::foundation::core::try_mint_heap_array_zeroed;
using ::foundation::core::WriteLease;

// The allocation tag passes the gate of the mint, and a different tag does
// not.
static_assert(::foundation::core::CanMintHeapArray<int, alignof(int), ::foundation::effects::Alloc>);
static_assert(!::foundation::core::CanMintHeapArray<int, alignof(int), ::foundation::effects::IO>);

// The count of live CountedCopy objects.  An array must end each element
// one time and leak none.
int live_copies = 0;

class CountedCopy {
public:
    explicit CountedCopy(int label) noexcept : label_{label} { ++live_copies; }
    CountedCopy(CountedCopy const& other) noexcept : label_{other.label_} { ++live_copies; }
    CountedCopy& operator=(CountedCopy const&) = delete;
    ~CountedCopy() { --live_copies; }

    [[nodiscard]] int label() const noexcept { return label_; }

private:
    int label_ = 0;
};

void test_empty_array() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<std::uint32_t> const empty =
        mint_heap_array(alloc, ::foundation::core::HeapCount<std::uint32_t>::constant<0>(), std::uint32_t{5});
    CRUCIBLE_FATAL_INVARIANT(empty.size() == 0);
    CRUCIBLE_FATAL_INVARIANT(empty.view().size() == 0);
    CRUCIBLE_FATAL_INVARIANT(!empty.get(0).is_some());
    int turns = 0;
    for (std::uint32_t const element : empty) {
        static_cast<void>(element);
        ++turns;
    }
    CRUCIBLE_FATAL_INVARIANT(turns == 0);

    HeapArray<std::uint32_t> const unminted{};
    CRUCIBLE_FATAL_INVARIANT(unminted.size() == 0);
}

void test_fill_and_reads() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<std::uint32_t> numbers =
        mint_heap_array(alloc, ::foundation::core::HeapCount<std::uint32_t>::constant<1000>(), std::uint32_t{7});
    CRUCIBLE_FATAL_INVARIANT(numbers.size() == 1000);
    for (std::uint32_t const element : numbers) {
        CRUCIBLE_FATAL_INVARIANT(element == 7);
    }
    numbers = ::foundation::core::with_mut(
        std::move(numbers), [](auto run) noexcept { ::foundation::core::fill(std::move(run), std::uint32_t{3}); });
    std::size_t total = 0;
    for (std::uint32_t const element : numbers) {
        total += element;
    }
    CRUCIBLE_FATAL_INVARIANT(total == 3000);

    // get gives the element below the count, and no value at the count.
    CRUCIBLE_FATAL_INVARIANT(*numbers.get(999).expect("the position is below the count") == 3);
    CRUCIBLE_FATAL_INVARIANT(!numbers.get(1000).is_some());
    numbers.set(10, std::uint32_t{11});
    HeapArray<std::uint32_t> const& fixed = numbers;
    CRUCIBLE_FATAL_INVARIANT(*fixed.get(10).expect("the position is below the count") == 11);

    // The reverse loop reads the last element first.
    for (std::uint32_t const element : numbers.reverse()) {
        CRUCIBLE_FATAL_INVARIANT(element == 3);
        break;
    }
}

// The element door of an array that is not const lends an element in place
// only when two threads can write it, and a body that only reads a plain
// element takes the const door.
template <class T>
concept writes_in_place =
    requires(HeapArray<T>& array) { array.with_element(std::size_t{0}, [](T&) noexcept {}, [] noexcept {}); };
template <class T>
concept reads_in_place =
    requires(HeapArray<T>& array) { array.with_element(std::size_t{0}, [](T const&) noexcept {}, [] noexcept {}); };
static_assert(writes_in_place<::foundation::core::Atomic<std::uint64_t>>);
static_assert(!writes_in_place<std::uint64_t> && reads_in_place<std::uint64_t>);

// The element door writes one element in place below the count when two
// threads can write the element (an Atomic cell), and gives the result of
// on_some.  At the count and past it, on_none runs, and no element changes.
// A plain element has no writer in place: a body that only reads it takes
// the const door, also on an array that is not const.  An empty array runs
// on_none for each position.  The holder Keyed of test_core_keyed.cpp writes
// a plain element in place.
void test_element_door_writes_in_place() {
    using Cell = ::foundation::core::Atomic<std::uint64_t>;
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<Cell> cells = mint_heap_array_with<Cell>(alloc, ::foundation::core::HeapCount<Cell>::constant<4>(),
                                                       [](std::size_t) noexcept { return Cell{1}; });
    int const steps = cells.with_element(
        2,
        [](Cell& cell) noexcept {
            cell.store_release(17);
            return 1;
        },
        [] noexcept { return 0; });
    int const missed = cells.with_element(
        4,
        [](Cell& cell) noexcept {
            cell.store_release(0);
            return 1;
        },
        [] noexcept { return 0; });
    CRUCIBLE_FATAL_INVARIANT(steps == 1 && missed == 0);
    std::uint64_t total = 0;
    for (Cell const& cell : cells) {
        total += cell.load_acquire();
    }
    CRUCIBLE_FATAL_INVARIANT(total == 1 + 1 + 17 + 1);

    HeapArray<std::uint64_t> words =
        mint_heap_array(alloc, ::foundation::core::HeapCount<std::uint64_t>::constant<4>(), std::uint64_t{1});
    std::uint64_t const updated = words.update(2, [](std::uint64_t& word) noexcept {
        word |= 16;
        return word;
    });
    HeapArray<std::uint64_t> const& read = words;
    std::uint64_t const third = read.with_element(
        2, [](std::uint64_t const& word) noexcept { return word; }, [] noexcept { return std::uint64_t{0}; });
    std::uint64_t const first = words.with_element(
        0, [](std::uint64_t const& word) noexcept { return word; }, [] noexcept { return std::uint64_t{0}; });
    CRUCIBLE_FATAL_INVARIANT(updated == 17 && third == 17 && first == 1);

    HeapArray<Cell> empty{};
    bool const is_none = empty.with_element(0, [](Cell&) noexcept { return false; }, [] noexcept { return true; });
    CRUCIBLE_FATAL_INVARIANT(is_none);
}

template <std::size_t Alignment>
void test_alignment() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    for (std::size_t count = 1; count < 70; count += 23) {
        HeapArray<std::uint8_t, ::foundation::core::Alloc, Alignment> bytes = mint_heap_array<std::uint8_t, Alignment>(
            alloc,
            ::foundation::core::HeapCount<std::uint8_t, Alignment>::expect_fits(count,
                                                                                "the count of the test fits a layout"),
            0);
        auto const first = bytes.get(0).expect("the array holds an element");
        CRUCIBLE_FATAL_INVARIANT(::foundation::core::address_of(first).template is_aligned<Alignment>());
        CRUCIBLE_FATAL_INVARIANT(bytes.size() == count);
    }
}

void test_each_alignment() {
    test_alignment<1>();
    test_alignment<16>();
    test_alignment<64>();
    test_alignment<4096>();
    // The alignment of a huge page: each element takes a whole aligned huge
    // page of storage.
    test_alignment<std::size_t{2} << 20>();
}

// A value that refuses a start over bytes, the shape of a provenance tag:
// only its own constructor builds it.  The fill mint and the mint that
// builds in place give it, and each element reads the value of its
// constructor.
struct[[= ::foundation::lifetime::no_start_over_bytes{}]] Stamped {
    std::uint64_t origin = 7;
};

void test_sealed_element() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<Stamped, ::foundation::core::Alloc, 64> const filled =
        mint_heap_array<Stamped, 64>(alloc, ::foundation::core::HeapCount<Stamped, 64>::constant<3>(), Stamped{});
    HeapArray<Stamped> const built = mint_heap_array_with<Stamped>(
        alloc, ::foundation::core::HeapCount<Stamped>::constant<3>(), [](std::size_t) noexcept { return Stamped{}; });
    for (Stamped const& element : filled) {
        CRUCIBLE_FATAL_INVARIANT(element.origin == 7);
    }
    for (Stamped const& element : built) {
        CRUCIBLE_FATAL_INVARIANT(element.origin == 7);
    }
}

// Moves the source into the target through two names, as an alias of two
// references does in a program.  The kind self-move of the rule must-consume
// refuses a self-move that one function names.
[[gnu::noinline]] void move_into(HeapArray<CountedCopy>& target, HeapArray<CountedCopy>& source) noexcept {
    target = std::move(source);
}

void test_destruction_counts() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    {
        CountedCopy const fill{4};
        HeapArray<CountedCopy> first =
            mint_heap_array(alloc, ::foundation::core::HeapCount<CountedCopy>::constant<5>(), fill);
        CRUCIBLE_FATAL_INVARIANT(live_copies == 6);
        HeapArray<CountedCopy> second{std::move(first)};
        CRUCIBLE_FATAL_INVARIANT(live_copies == 6);
        CRUCIBLE_FATAL_INVARIANT(second.size() == 5);

        HeapArray<CountedCopy> third =
            mint_heap_array(alloc, ::foundation::core::HeapCount<CountedCopy>::constant<2>(), fill);
        CRUCIBLE_FATAL_INVARIANT(live_copies == 8);
        // The assignment ends each element that the target held.
        third = std::move(second);
        CRUCIBLE_FATAL_INVARIANT(live_copies == 6);
        CRUCIBLE_FATAL_INVARIANT(third.size() == 5);
        for (CountedCopy const& element : third) {
            CRUCIBLE_FATAL_INVARIANT(element.label() == 4);
        }

        move_into(third, third);
        CRUCIBLE_FATAL_INVARIANT(live_copies == 6);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[destruction-counts](moved-use): a move of an object into itself through two names keeps the object")
        CRUCIBLE_FATAL_INVARIANT(third.size() == 5);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }
    CRUCIBLE_FATAL_INVARIANT(live_copies == 0);
}

void test_equality() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<int> const left = mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<4>(), 2);
    HeapArray<int> right = mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<4>(), 2);
    HeapArray<int> const shorter = mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<3>(), 2);
    CRUCIBLE_FATAL_INVARIANT(left == right);
    CRUCIBLE_FATAL_INVARIANT(!(left == shorter));
    right.set(3, 5);
    CRUCIBLE_FATAL_INVARIANT(!(left == right));
}

// Two arrays order as the first pair of elements that differ, and a prefix
// orders first.  A double element orders by the totalOrder of IEEE 754, so
// -0.0 orders before +0.0, and the two arrays are not equal.
void test_order() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<int> const prefix = mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<3>(), 2);
    HeapArray<int> longer = mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<4>(), 2);
    CRUCIBLE_FATAL_INVARIANT(prefix < longer);
    CRUCIBLE_FATAL_INVARIANT(longer > prefix);
    longer.set(0, 1);
    CRUCIBLE_FATAL_INVARIANT(longer < prefix);
    HeapArray<double> const negative_zero =
        mint_heap_array(alloc, ::foundation::core::HeapCount<double>::constant<2>(), -0.0);
    HeapArray<double> const positive_zero =
        mint_heap_array(alloc, ::foundation::core::HeapCount<double>::constant<2>(), 0.0);
    CRUCIBLE_FATAL_INVARIANT(negative_zero < positive_zero);
    CRUCIBLE_FATAL_INVARIANT(!(negative_zero == positive_zero));
    // The canonical NaN equals itself, by the float rule of equal.
    HeapArray<double> const first_nan = mint_heap_array(alloc, ::foundation::core::HeapCount<double>::constant<2>(),
                                                        ::foundation::core::quiet_nan_of<double>);
    HeapArray<double> const second_nan = mint_heap_array(alloc, ::foundation::core::HeapCount<double>::constant<2>(),
                                                         ::foundation::core::quiet_nan_of<double>);
    CRUCIBLE_FATAL_INVARIANT(first_nan == second_nan);
}

// A count past the most elements of a layout is no HeapCount, so the boundary
// of the count refuses it, and the expect of a caller ends the process before
// the mint.  The call runs in a child through expect_dies of the Check family.
void test_too_long_aborts(::fixy::TestRunnerCtx const& test) {
    using Count = ::foundation::core::HeapCount<std::uint64_t>;
    CRUCIBLE_FATAL_INVARIANT(Count::check(~std::size_t{0} / 4).is_none());
    CRUCIBLE_FATAL_INVARIANT(Count::check(Count::kMostElements + 1).is_none());
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            HeapArray<std::uint64_t> const huge = mint_heap_array(
                ::foundation::effects::testing::test().alloc,
                Count::check(~std::size_t{0} / 4).expect("a count of the words of a layout"), std::uint64_t{0});
            static_cast<void>(huge);
        },
        ::foundation::core::TextView{"foundation: fatal: a count of the words of a layout"});
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            HeapArray<std::uint64_t> const huge = mint_heap_array(
                ::foundation::effects::testing::test().alloc,
                Count::expect_fits(Count::kMostElements + 1, "a count of the words of a layout"), std::uint64_t{0});
            static_cast<void>(huge);
        },
        ::foundation::core::TextView{"foundation: fatal: a count of the words of a layout"});
}

// A View can hold more elements than a layout holds: a View of one byte past
// the 2^40 bytes of the largest block.  Its copy takes the count through
// expect_fits, which ends the process before the allocation and before a
// read of an element.  The View names one byte of the test, and the copy
// reads none of it.  The call runs in a child through expect_dies of the
// Check family.
void test_copy_past_layout_aborts(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            std::byte const anchor{0};
            ::foundation::core::View<std::byte const> const long_view = ::foundation::core::mint_foreign_view(
                &anchor, ElementCount{::foundation::core::HeapCount<std::byte>::kMostElements + 1});
            HeapArray<std::byte> const copied =
                mint_heap_array_copy<std::byte>(::foundation::effects::testing::test().alloc, long_view);
            static_cast<void>(copied);
        },
        ::foundation::core::TextView{"foundation: fatal: a copied View fits a layout of its element"});
}

// A copy of a HeapArray takes the element, the alignment and the count of the
// source, with no test of the count: a copy of a full array holds the same
// elements at the same alignment, and a copy of the empty array is empty.
void test_copy_of_array() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    using WideCount = ::foundation::core::HeapCount<std::size_t, 64>;
    HeapArray<std::size_t, ::foundation::core::Alloc, 64> const source = mint_heap_array_with<std::size_t, 64>(
        alloc, WideCount::constant<5>(), [](std::size_t position) noexcept { return position * 3; });
    HeapArray<std::size_t, ::foundation::core::Alloc, 64> const copied = mint_heap_array_copy(alloc, source);
    CRUCIBLE_FATAL_INVARIANT(copied == source);
    CRUCIBLE_FATAL_INVARIANT(WideCount::of(copied).raw() == 5);
    auto const first = copied.get(0).expect("the copy holds 5 elements");
    CRUCIBLE_FATAL_INVARIANT(::foundation::core::address_of(first).template is_aligned<64>());
    HeapArray<std::size_t, ::foundation::core::Alloc, 64> const empty{};
    HeapArray<std::size_t, ::foundation::core::Alloc, 64> const copied_empty = mint_heap_array_copy(alloc, empty);
    CRUCIBLE_FATAL_INVARIANT(copied_empty.size() == 0);
    {
        HeapArray<CountedCopy> const counted =
            mint_heap_array(alloc, ::foundation::core::HeapCount<CountedCopy>::constant<3>(), CountedCopy{7});
        HeapArray<CountedCopy> const counted_copy = mint_heap_array_copy(alloc, counted);
        CRUCIBLE_FATAL_INVARIANT(live_copies == 6 && counted_copy.size() == 3);
        CRUCIBLE_FATAL_INVARIANT(counted_copy.get(2).expect("3 elements")->label() == 7);
    }
    CRUCIBLE_FATAL_INVARIANT(live_copies == 0);
}

// An element whose value is a secret.  The release of an array of it clears
// each byte of its elements with the kept clear before the storage goes back.
struct[[= ::foundation::core::secret_payload{}]] SecretWord final {
    std::uint64_t value = 0;

    constexpr explicit SecretWord(std::uint64_t word) noexcept : value{word} {}
    SecretWord(SecretWord const&) = delete("a secret has one holder");
    SecretWord& operator=(SecretWord const&) = delete("a secret has one holder");
    constexpr SecretWord(SecretWord&& other) noexcept : value{other.value} {
        ::foundation::core::zeroize_bytes(other.value);
    }
    SecretWord& operator=(SecretWord&&) = delete("the word is built once");
    constexpr ~SecretWord() { ::foundation::core::zeroize_bytes(value); }
};

// The end of a full, a moved-from and an empty array of a secret element
// runs the clear and the release with its bytes, one time for each storage:
// AddressSanitizer reads a second release or a write past the storage, and
// the leak check reads storage that no release gave back.
void test_secret_elements_end() {
    static_assert(::foundation::core::HoldsSecret<SecretWord>);
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    constexpr auto word_at = [](std::size_t position) noexcept { return SecretWord{std::uint64_t{position} + 41}; };
    {
        HeapArray<SecretWord> const full = ::foundation::core::mint_heap_array_with<SecretWord>(
            alloc, ::foundation::core::HeapCount<SecretWord>::constant<9>(), word_at);
        CRUCIBLE_FATAL_INVARIANT(full.size() == 9);
    }
    {
        HeapArray<SecretWord> source = ::foundation::core::mint_heap_array_with<SecretWord>(
            alloc, ::foundation::core::HeapCount<SecretWord>::constant<3>(), word_at);
        HeapArray<SecretWord> const taker = std::move(source);
        CRUCIBLE_FATAL_INVARIANT(taker.size() == 3);
    }
    { HeapArray<SecretWord> const empty{}; }
}

// The doors of a HeapCount that take a typed source test nothing: the count
// of an array of the same element and alignment, the count of a slot count,
// and an unsigned number whose type bounds it.  A count of zero mints the
// empty array.
void test_heap_count_doors() {
    using Count = ::foundation::core::HeapCount<std::uint64_t>;
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<std::uint64_t> const nine = mint_heap_array(alloc, Count::constant<9>(), std::uint64_t{3});
    CRUCIBLE_FATAL_INVARIANT(Count::of(nine).raw() == 9);
    HeapArray<std::uint64_t> const copy = mint_heap_array(alloc, Count::of(nine), std::uint64_t{4});
    CRUCIBLE_FATAL_INVARIANT(copy.size() == 9);
    auto const slots = ::foundation::alloc::SlotCount<std::uint64_t>::constant<5>();
    CRUCIBLE_FATAL_INVARIANT(Count::of(slots).raw() == 5);
    std::uint32_t const width = 7;
    CRUCIBLE_FATAL_INVARIANT(Count::of_width(width).raw() == 7);
    CRUCIBLE_FATAL_INVARIANT(Count::check(0).is_some() && Count::check(Count::kMostElements).is_some());
    HeapArray<std::uint64_t> const empty = mint_heap_array(alloc, Count::check(0).expect("zero is a count"), 0);
    CRUCIBLE_FATAL_INVARIANT(empty.size() == 0 && empty.view().size() == 0);
}

// The try forms of the four mints that take a count give the array of the
// plain mint for a small count, and the empty array for a count of zero.
void test_try_forms_give_arrays() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<std::uint32_t> const filled =
        try_mint_heap_array(alloc, ElementCount{4}, std::uint32_t{7}).expect("four elements fit");
    CRUCIBLE_FATAL_INVARIANT(filled.size() == 4);
    for (std::uint32_t const element : filled) {
        CRUCIBLE_FATAL_INVARIANT(element == 7);
    }
    CRUCIBLE_FATAL_INVARIANT(try_mint_heap_array(alloc, ElementCount{0}, std::uint32_t{7}).expect("no element").size()
                             == 0);

    HeapArray<std::uint32_t> const built =
        try_mint_heap_array_with<std::uint32_t>(alloc, ElementCount{3}, [](std::size_t position) noexcept {
            return static_cast<std::uint32_t>(position * 10);
        }).expect("three elements fit");
    CRUCIBLE_FATAL_INVARIANT(built.size() == 3);
    CRUCIBLE_FATAL_INVARIANT(*built.get(2).expect("the position is below the count") == 20);

    HeapArray<std::uint64_t, ::foundation::core::Alloc, 64> const zeros =
        try_mint_heap_array_zeroed<std::uint64_t, 64>(alloc, ElementCount{5}).expect("five elements fit");
    CRUCIBLE_FATAL_INVARIANT(zeros.size() == 5);
    for (std::uint64_t const element : zeros) {
        CRUCIBLE_FATAL_INVARIANT(element == 0);
    }

    auto const put_two = [](WriteLease<std::uint32_t>& lease) noexcept {
        lease.put(5);
        lease.put(6);
    };
    HeapArray<std::uint32_t> const written =
        try_mint_heap_array_written<std::uint32_t>(alloc, ElementCount{2}, put_two).expect("two elements fit");
    CRUCIBLE_FATAL_INVARIANT(written.size() == 2);
    CRUCIBLE_FATAL_INVARIANT(*written.get(1).expect("the position is below the count") == 6);
}

// The error of a try form, or window_full for a form that gave the array: no
// door gives window_full before the allocator of the base, so no case below
// expects it.
template <class Taken>
[[nodiscard]] ::foundation::alloc::AllocError alloc_error_of(Taken const& taken) noexcept {
    return taken.err().value_or(::foundation::alloc::AllocError::window_full);
}

// Each try form refuses a count from outside the program with an error, in a
// child under an address-space limit (limited_child.h).  A count of two times
// the margin of the limit gives out_of_memory.  A count whose bytes pass
// kMaxBlockBytes gives layout_too_large, and so does a count past the largest
// View, which the plain mint ends the process for.  An init and a writer do
// not run after a refusal.
void test_try_forms_refuse_counts(::fixy::TestRunnerCtx const& test) {
    using ::foundation::alloc::AllocError;
    ElementCount const past_limit{2 * ::crucible::test::kChildMargin / sizeof(std::uint64_t)};
    ElementCount const too_large{::foundation::alloc::kMaxBlockBytes / sizeof(std::uint64_t) + 1};
    ElementCount const past_view{~std::size_t{0} / 4};
    ::crucible::test::require_clean_exit(
        test, ::crucible::test::run_under_limit(test, [&test, past_limit, too_large, past_view] noexcept {
            ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
            bool is_called = false;
            auto const init = [&is_called](std::size_t /*position*/) noexcept {
                is_called = true;
                return std::uint64_t{0};
            };
            auto const writer = [&is_called](WriteLease<std::uint64_t>& /*lease*/) noexcept { is_called = true; };
            ::foundation::core::FixedArray<ElementCount, 3> const counts{past_limit, too_large, past_view};
            for (ElementCount const count : counts) {
                AllocError const expected =
                    count == past_limit ? AllocError::out_of_memory : AllocError::layout_too_large;
                AllocError const filled = alloc_error_of(try_mint_heap_array(alloc, count, std::uint64_t{0}));
                AllocError const built = alloc_error_of(try_mint_heap_array_with<std::uint64_t>(alloc, count, init));
                AllocError const zeroed = alloc_error_of(try_mint_heap_array_zeroed<std::uint64_t>(alloc, count));
                AllocError const written =
                    alloc_error_of(try_mint_heap_array_written<std::uint64_t>(alloc, count, writer));
                CRUCIBLE_TEST_ASSERT(test, filled == expected && built == expected);
                CRUCIBLE_TEST_ASSERT(test, zeroed == expected && written == expected);
            }
            CRUCIBLE_TEST_ASSERT(test, !is_called);
            // The mint with a note gives the empty array and keeps the reason.  The next mint with that note takes
            // nothing, and a mint with a note of no refusal gives its array.
            ::foundation::core::TakeNote note{};
            ::foundation::core::TakeNote other{};
            auto const count_of = [](std::size_t count) noexcept {
                return ::foundation::core::HeapCount<std::uint64_t>::check(count).expect("the count fits a layout");
            };
            auto const refused = mint_heap_array(alloc, count_of(past_limit.raw()), std::uint64_t{5}, note);
            auto const skipped = mint_heap_array(alloc, count_of(3), std::uint64_t{5}, note);
            auto const taken = mint_heap_array(alloc, count_of(3), std::uint64_t{5}, other);
            CRUCIBLE_TEST_ASSERT(test, refused.size() == 0 && skipped.size() == 0);
            CRUCIBLE_TEST_ASSERT(test, taken.size() == 3 && other.refusal().is_none());
            CRUCIBLE_TEST_ASSERT(test, *taken.get(2).expect("the array has three elements") == 5);
            CRUCIBLE_TEST_ASSERT(test, note.refusal().is_some_and([](AllocError reason) noexcept {
                return reason == AllocError::out_of_memory;
            }));
        }));
}

// The end of fresh storage that no array took (FreshHeapElements of Array.h).
// A token that a path drops gives its storage back one time, and so do a
// token that a move empties and the token that took its storage.  The cases
// run in the test process, so the leak check of AddressSanitizer at the end
// of the test reads a leak of a token that gives nothing back, and the
// sanitizer ends the test at a second release.  A test reaches the token only
// through the door of namespace detail that the mints call.
void test_fresh_storage_ends_once() {
    using Count = ::foundation::core::HeapCount<std::uint64_t, 8>;
    using ::foundation::effects::Alloc;
    Alloc const alloc = ::foundation::effects::testing::test().alloc;
    {
        [[maybe_unused]] auto const dropped =
            ::foundation::core::detail::fresh_heap_elements_<std::uint64_t, 8, Alloc>(alloc, Count::constant<16>());
    }
    {
        auto moved_from =
            ::foundation::core::detail::fresh_heap_elements_<std::uint64_t, 8, Alloc>(alloc, Count::constant<16>());
        [[maybe_unused]] auto const taker = std::move(moved_from);
    }
}

// The property: an array of a random count and a random fill holds the fill
// at each position, get agrees with the count, and a write through get
// shows in the loop.  A plain count and a plain sum are the model.  The
// written value is fill + 1 modulo 2^32, so the model takes the old fill out
// of the sum and the written value in, also for the largest fill.
struct FilledArray {
    std::size_t count = 0;
    // The position of the write, below a count that is not zero.
    std::size_t position = 0;
    std::uint32_t fill = 0;
    std::uint32_t padding = 0;
};

[[nodiscard]] bool agrees_with_the_sum(FilledArray const& case_of) noexcept {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<std::uint32_t> array = mint_heap_array(
        alloc,
        ::foundation::core::HeapCount<std::uint32_t>::expect_fits(case_of.count, "the count of the test fits a layout"),
        case_of.fill);
    if (array.size() != case_of.count) return false;
    std::uint64_t model_sum = static_cast<std::uint64_t>(case_of.fill) * case_of.count;
    if (case_of.count != 0) {
        std::uint32_t const written = case_of.fill + 1;
        array.set(case_of.position, written);
        model_sum = model_sum - case_of.fill + written;
    }
    std::uint64_t sum = 0;
    for (std::uint32_t const element : array) {
        sum += element;
    }
    return sum == model_sum && !array.get(case_of.count).is_some();
}

void test_agrees_with_plain_model(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(test, plan, "a HeapArray of a count and a fill agrees with the model", RunCount{256},
             [](Draw& draw) noexcept {
                 std::size_t const count = draw.integer<std::size_t>(0, 299);
                 std::uint32_t const fill = draw.integer<std::uint32_t>(0, 0xFFFFFFFFu);
                 std::size_t const position = count == 0 ? 0 : draw.integer<std::size_t>(0, count - 1);
                 return agrees_with_the_sum(FilledArray{count, position, fill, 0});
             });
    // The largest fill: the write wraps to 0, and a model that adds 1 to the
    // sum gives a sum that is 2^32 too large.
    CRUCIBLE_FATAL_INVARIANT(agrees_with_the_sum(FilledArray{3, 1, 0xFFFFFFFFu, 0}));
}

// An element whose address is its identity.  It keeps the address of its
// construction, and it does not copy or move.
class Anchored {
public:
    explicit Anchored(std::size_t position) noexcept
        : home_{::foundation::core::address_of(::foundation::core::to(*this))}, position_{position} {}
    Anchored(Anchored const&) = delete;
    Anchored(Anchored&&) = delete;
    Anchored& operator=(Anchored const&) = delete;
    Anchored& operator=(Anchored&&) = delete;

    [[nodiscard]] bool is_at_home() const noexcept {
        return ::foundation::core::address_of(::foundation::core::to(*this)) == home_;
    }
    [[nodiscard]] std::size_t position() const noexcept { return position_; }

private:
    ::foundation::core::Address home_;
    std::size_t position_ = 0;
};

// mint_heap_array_with builds each element at its home, from the result of
// init at its position, in the order of the positions.
void test_with_builds_in_place() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    std::size_t calls = 0;
    HeapArray<Anchored> const anchored = mint_heap_array_with<Anchored>(
        alloc, ::foundation::core::HeapCount<Anchored>::constant<37>(), [&](std::size_t position) noexcept {
            CRUCIBLE_FATAL_INVARIANT(position == calls);
            ++calls;
            return Anchored{position};
        });
    CRUCIBLE_FATAL_INVARIANT(calls == 37 && anchored.size() == 37);
    std::size_t expected = 0;
    for (Anchored const& element : anchored) {
        CRUCIBLE_FATAL_INVARIANT(element.is_at_home());
        CRUCIBLE_FATAL_INVARIANT(element.position() == expected);
        ++expected;
    }

    // An Atomic is pinned, and each cell builds in place at the alignment of
    // a cache line.
    using Cell = ::foundation::core::Atomic<std::uint64_t>;
    HeapArray<Cell, ::foundation::core::Alloc, 64> const cells =
        mint_heap_array_with<Cell, 64>(alloc, ::foundation::core::HeapCount<Cell, 64>::constant<5>(),
                                       [](std::size_t position) noexcept { return Cell{position * 3}; });
    std::uint64_t total = 0;
    for (Cell const& cell : cells) {
        total += cell.load_acquire();
    }
    CRUCIBLE_FATAL_INVARIANT(total == 3 * (0 + 1 + 2 + 3 + 4));
    CRUCIBLE_FATAL_INVARIANT(
        ::foundation::core::address_of(cells.get(0).expect("the array holds a cell")).is_aligned<64>());

    // A count of zero calls init no time and allocates nothing.
    HeapArray<Anchored> const empty = mint_heap_array_with<Anchored>(
        alloc, ::foundation::core::HeapCount<Anchored>::constant<0>(), [&](std::size_t position) noexcept {
            ++calls;
            return Anchored{position};
        });
    CRUCIBLE_FATAL_INVARIANT(empty.size() == 0 && calls == 37);

    // The array ends each element that init built.
    {
        CountedCopy const label{9};
        HeapArray<CountedCopy> const counted = mint_heap_array_with<CountedCopy>(
            alloc, ::foundation::core::HeapCount<CountedCopy>::constant<4>(),
            [](std::size_t position) noexcept { return CountedCopy{static_cast<int>(position)}; });
        CRUCIBLE_FATAL_INVARIANT(live_copies == 5);
        CRUCIBLE_FATAL_INVARIANT(counted.get(3).expect("the position is below the count")->label() == 3);
    }
    CRUCIBLE_FATAL_INVARIANT(live_copies == 0);
}

// mint_heap_array_copy copies each element of a View, and the copy owns its
// own storage.
void test_copy_of_view() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<std::uint32_t> source =
        mint_heap_array(alloc, ::foundation::core::HeapCount<std::uint32_t>::constant<9>(), std::uint32_t{4});
    source.set(8, std::uint32_t{11});
    HeapArray<std::uint32_t> copied = mint_heap_array_copy<std::uint32_t>(alloc, source.view());
    CRUCIBLE_FATAL_INVARIANT(copied == source);
    copied.set(0, std::uint32_t{2});
    CRUCIBLE_FATAL_INVARIANT(*source.get(0).expect("the position is below the count") == 4);

    HeapArray<std::uint32_t, ::foundation::core::Alloc, 64> const window =
        mint_heap_array_copy<std::uint32_t, 64>(alloc, source.view().window(7, 2).expect("two elements fit"));
    CRUCIBLE_FATAL_INVARIANT(window.size() == 2);
    CRUCIBLE_FATAL_INVARIANT(*window.get(1).expect("the position is below the count") == 11);

    HeapArray<std::uint32_t> const nothing =
        mint_heap_array_copy<std::uint32_t>(alloc, ::foundation::core::View<std::uint32_t const>{});
    CRUCIBLE_FATAL_INVARIANT(nothing.size() == 0);
}

// mint_heap_array_zeroed gives zero in each element.  The bytes of an array
// that the test frees before the mint hold a pattern, so a block that the
// allocator gives again with that pattern fails the test.
void test_zeroed() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    {
        HeapArray<std::uint64_t, ::foundation::core::Alloc, 64> const poison = mint_heap_array<std::uint64_t, 64>(
            alloc, ::foundation::core::HeapCount<std::uint64_t, 64>::constant<512>(), 0xABABABABABABABABu);
        CRUCIBLE_FATAL_INVARIANT(poison.size() == 512);
    }
    HeapArray<std::uint64_t, ::foundation::core::Alloc, 64> const zeros = mint_heap_array_zeroed<std::uint64_t, 64>(
        alloc, ::foundation::core::HeapCount<std::uint64_t, 64>::constant<512>());
    CRUCIBLE_FATAL_INVARIANT(zeros.size() == 512);
    for (std::uint64_t const element : zeros) {
        CRUCIBLE_FATAL_INVARIANT(element == 0);
    }

    // The mint writes bytes and runs no constructor, so a member initializer
    // gives no value to an element.
    struct Sample {
        std::uint32_t count = 7;
        double weight = 1.5;
    };
    HeapArray<Sample> const samples =
        mint_heap_array_zeroed<Sample>(alloc, ::foundation::core::HeapCount<Sample>::constant<3>());
    for (Sample const& sample : samples) {
        CRUCIBLE_FATAL_INVARIANT(sample.count == 0);
        CRUCIBLE_FATAL_INVARIANT(::foundation::core::bit_cast<std::uint64_t>(sample.weight) == 0);
    }
    CRUCIBLE_FATAL_INVARIANT(
        mint_heap_array_zeroed<std::uint8_t>(alloc, ::foundation::core::HeapCount<std::uint8_t>::constant<0>()).size()
        == 0);
}

// mint_heap_array_written gives the elements that the writer put through
// its lease, in order, one value at a time or one run at a time.
void test_written() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<std::uint32_t> const run =
        mint_heap_array(alloc, ::foundation::core::HeapCount<std::uint32_t>::constant<3>(), std::uint32_t{40});
    HeapArray<std::uint32_t, ::foundation::core::Alloc, 64> const written = mint_heap_array_written<std::uint32_t, 64>(
        alloc, ::foundation::core::HeapCount<std::uint32_t, 64>::constant<6>(),
        [&](WriteLease<std::uint32_t>& lease) noexcept {
            CRUCIBLE_FATAL_INVARIANT(lease.remaining() == 6);
            lease.put(1);
            lease.put(2);
            lease.put_run(run.view());
            CRUCIBLE_FATAL_INVARIANT(lease.remaining() == 1);
            lease.put(3);
        });
    CRUCIBLE_FATAL_INVARIANT(written.size() == 6);
    std::uint32_t total = 0;
    for (std::uint32_t const element : written) {
        total += element;
    }
    CRUCIBLE_FATAL_INVARIANT(total == 1 + 2 + 40 + 40 + 40 + 3);
    CRUCIBLE_FATAL_INVARIANT(*written.get(5).expect("the position is below the count") == 3);

    // A count of zero gives the writer a lease of no element.
    bool is_called = false;
    HeapArray<std::uint32_t> const empty =
        mint_heap_array_written<std::uint32_t>(alloc, ::foundation::core::HeapCount<std::uint32_t>::constant<0>(),
                                               [&](WriteLease<std::uint32_t>& lease) noexcept {
                                                   is_called = true;
                                                   lease.put_run(::foundation::core::View<std::uint32_t const>{});
                                               });
    CRUCIBLE_FATAL_INVARIANT(is_called && empty.size() == 0);
}

// A writer that leaves an element with no write, and a write past the last
// element, end the process before the array exists.  The mint gives the
// storage back first.  Each refused mint runs in a child through expect_dies
// of the Check family, and the exact writer is the control in the test
// process.
void test_written_aborts(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            HeapArray<std::uint32_t> const partial =
                mint_heap_array_written<std::uint32_t>(::foundation::effects::testing::test().alloc,
                                                       ::foundation::core::HeapCount<std::uint32_t>::constant<4>(),
                                                       [](WriteLease<std::uint32_t>& lease) noexcept { lease.put(1); });
            static_cast<void>(partial);
        },
        ::foundation::core::TextView{
            "foundation: fatal: the writer of mint_heap_array_written left 3 of 4 elements with no write, "
            "and gave 0 elements past the last one"});

    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            HeapArray<std::uint32_t> const longer = mint_heap_array_written<std::uint32_t>(
                ::foundation::effects::testing::test().alloc,
                ::foundation::core::HeapCount<std::uint32_t>::constant<1>(),
                [](WriteLease<std::uint32_t>& lease) noexcept {
                    lease.put(1);
                    lease.put(2);
                    CRUCIBLE_FATAL_INVARIANT(lease.remaining() == 0 && lease.refused() == 1);
                });
            static_cast<void>(longer);
        },
        ::foundation::core::TextView{
            "foundation: fatal: the writer of mint_heap_array_written left 0 of 1 elements with no write, "
            "and gave 1 elements past the last one"});

    HeapArray<std::uint32_t> const run =
        mint_heap_array(::foundation::effects::testing::test().alloc,
                        ::foundation::core::HeapCount<std::uint32_t>::constant<3>(), std::uint32_t{5});
    ::fixy::check::expect_dies(
        test,
        [&run] noexcept {
            HeapArray<std::uint32_t> const shorter = mint_heap_array_written<std::uint32_t>(
                ::foundation::effects::testing::test().alloc,
                ::foundation::core::HeapCount<std::uint32_t>::constant<2>(),
                [&run](WriteLease<std::uint32_t>& lease) noexcept {
                    lease.put_run(run.view());
                    CRUCIBLE_FATAL_INVARIANT(lease.remaining() == 2 && lease.refused() == 3);
                });
            static_cast<void>(shorter);
        },
        ::foundation::core::TextView{
            "foundation: fatal: the writer of mint_heap_array_written left 2 of 2 elements with no write, "
            "and gave 3 elements past the last one"});

    HeapArray<std::uint32_t> const exact = mint_heap_array_written<std::uint32_t>(
        ::foundation::effects::testing::test().alloc, ::foundation::core::HeapCount<std::uint32_t>::constant<2>(),
        [](WriteLease<std::uint32_t>& lease) noexcept {
            lease.put(1);
            lease.put(2);
        });
    CRUCIBLE_FATAL_INVARIANT(exact.size() == 2);
}

// An element that only moves, as the memory of a region of the store of the
// background thread does.  The move leaves the source with label zero.
class MoveOnly {
public:
    explicit MoveOnly(int label) noexcept : label_{label} {}
    MoveOnly(MoveOnly&& other) noexcept : label_{other.label_} { other.label_ = 0; }
    MoveOnly& operator=(MoveOnly&& other) noexcept {
        label_ = other.label_;
        other.label_ = 0;
        return *this;
    }
    MoveOnly(MoveOnly const&) = delete("an element of the test only moves");
    MoveOnly& operator=(MoveOnly const&) = delete("an element of the test only moves");

    [[nodiscard]] int label() const noexcept { return label_; }

private:
    int label_ = 0;
};

// exchange moves a value into the element at its position and gives back the
// element that the position held.  The other elements stay, and the count of
// the array stays.
void test_exchange_moves_in_and_gives_back() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<MoveOnly> array = mint_heap_array_with<MoveOnly>(
        alloc, ::foundation::core::HeapCount<MoveOnly>::constant<3>(),
        [](std::size_t position) noexcept { return MoveOnly{static_cast<int>(position) + 1}; });
    MoveOnly const held = array.exchange(1, MoveOnly{7});
    CRUCIBLE_FATAL_INVARIANT(held.label() == 2);
    CRUCIBLE_FATAL_INVARIANT(array.size() == 3);
    CRUCIBLE_FATAL_INVARIANT(array.view().get(0).expect("the array holds three elements")->label() == 1);
    CRUCIBLE_FATAL_INVARIANT(array.view().get(1).expect("the array holds three elements")->label() == 7);
    CRUCIBLE_FATAL_INVARIANT(array.view().get(2).expect("the array holds three elements")->label() == 3);
}

// An exchange at or past the count ends the process.  The exchange runs in a
// child through expect_dies of the Check family.
void test_exchange_past_the_count_aborts(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            HeapArray<int> array = mint_heap_array(::foundation::effects::testing::test().alloc,
                                                   ::foundation::core::HeapCount<int>::constant<2>(), 0);
            static_cast<void>(array.exchange(2, 5));
        },
        ::foundation::core::TextView{"foundation: fatal: an exchange at the position 2 of a HeapArray of 2 elements"});
}

// The count of the move assignments of AssignCounted.
int assignments = 0;

// An element whose move and end run no code of a caller, and whose move
// assignment is code of its own.  MoveRunsCode reads no assignment.
class AssignCounted {
public:
    explicit AssignCounted(int label) noexcept : label_{label} {}
    AssignCounted(AssignCounted&&) noexcept = default;
    AssignCounted& operator=(AssignCounted&& other) noexcept {
        ++assignments;
        label_ = other.label_;
        return *this;
    }
    AssignCounted(AssignCounted const&) = delete("an element of the test only moves");
    AssignCounted& operator=(AssignCounted const&) = delete("an element of the test only moves");
    ~AssignCounted() = default;

    [[nodiscard]] int label() const noexcept { return label_; }

private:
    int label_ = 0;
};
static_assert(!::foundation::core::MoveRunsCode<AssignCounted>);
static_assert(::foundation::core::AssignRunsCode<AssignCounted>);

// A sealed element: its move is the copy of its bytes, and its assignment is
// the written assignment of the byte seal, which does nothing.
struct SealedLabel final {
    int label = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};
static_assert(std::is_trivially_move_constructible_v<SealedLabel> && !std::is_trivially_move_assignable_v<SealedLabel>);
static_assert(!::foundation::core::AssignRunsCode<SealedLabel>);

// An element whose copy is code.  update copies the element out of the heap
// storage and puts it back while the array holds the storage, so it takes
// only a trivially copyable element, and this one has no update.
struct CopiedWithCode {
    int value = 0;
    CopiedWithCode() noexcept = default;
    CopiedWithCode(CopiedWithCode const& other) noexcept : value{other.value} {}
    CopiedWithCode(CopiedWithCode&&) noexcept = default;
    CopiedWithCode& operator=(CopiedWithCode const&) noexcept = default;
    CopiedWithCode& operator=(CopiedWithCode&&) noexcept = default;
    ~CopiedWithCode() = default;
};
static_assert(::foundation::core::UpdatableElement<CopiedWithCode>);
static_assert(!::foundation::core::HeapUpdatableElement<CopiedWithCode>);
static_assert(::foundation::core::HeapUpdatableElement<std::uint64_t>);
template <class Element>
concept HasUpdate = requires(HeapArray<Element>& array) { array.update(0, [](Element&) noexcept {}); };
static_assert(!HasUpdate<CopiedWithCode> && HasUpdate<std::uint64_t>);

// exchange and set of an element whose move runs no code of a caller end the
// moved-from element in its slot and start the value there.  They run no
// assignment of the element, because an assignment can reach the array
// through a second name while the array holds its storage.
void test_exchange_runs_no_assignment() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<AssignCounted> array = mint_heap_array_with<AssignCounted>(
        alloc, ::foundation::core::HeapCount<AssignCounted>::constant<2>(),
        [](std::size_t position) noexcept { return AssignCounted{static_cast<int>(position) + 1}; });
    AssignCounted const held = array.exchange(0, AssignCounted{5});
    array.set(1, AssignCounted{6});
    CRUCIBLE_FATAL_INVARIANT(held.label() == 1 && assignments == 0);
    CRUCIBLE_FATAL_INVARIANT(array.view().get(0).expect("the array holds two elements")->label() == 5);
    CRUCIBLE_FATAL_INVARIANT(array.view().get(1).expect("the array holds two elements")->label() == 6);
}

// exchange and set of a sealed element assign it in its slot: the assignment
// runs no code of a caller (AssignRunsCode), so the array keeps its storage.
void test_exchange_of_a_sealed_element() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<SealedLabel> array = mint_heap_array_with<SealedLabel>(
        alloc, ::foundation::core::HeapCount<SealedLabel>::constant<2>(),
        [](std::size_t position) noexcept { return SealedLabel{.label = static_cast<int>(position) + 1}; });
    SealedLabel const held = array.exchange(0, SealedLabel{.label = 5});
    array.set(1, SealedLabel{.label = 6});
    CRUCIBLE_FATAL_INVARIANT(held.label == 1 && array.size() == 2);
    CRUCIBLE_FATAL_INVARIANT(array.view().get(0).expect("the array holds two elements")->label == 5);
    CRUCIBLE_FATAL_INVARIANT(array.view().get(1).expect("the array holds two elements")->label == 6);
}

// set puts a value at its position and ends the element that the position
// held.  The other elements stay, and the count of the array stays.
void test_set_puts_a_value_and_ends_the_old_one() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<MoveOnly> array = mint_heap_array_with<MoveOnly>(
        alloc, ::foundation::core::HeapCount<MoveOnly>::constant<3>(),
        [](std::size_t position) noexcept { return MoveOnly{static_cast<int>(position) + 1}; });
    array.set(1, MoveOnly{7});
    CRUCIBLE_FATAL_INVARIANT(array.size() == 3);
    CRUCIBLE_FATAL_INVARIANT(array.view().get(0).expect("the array holds three elements")->label() == 1);
    CRUCIBLE_FATAL_INVARIANT(array.view().get(1).expect("the array holds three elements")->label() == 7);
    CRUCIBLE_FATAL_INVARIANT(array.view().get(2).expect("the array holds three elements")->label() == 3);

    HeapArray<int> words = mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<2>(), 4);
    int const nine = 9;
    words.set(0, nine);
    words.set(1, 5);
    CRUCIBLE_FATAL_INVARIANT(*words.view().get(0).expect("the array holds two elements") == 9);
    CRUCIBLE_FATAL_INVARIANT(*words.view().get(1).expect("the array holds two elements") == 5);

    // The end of the old element: a HeapArray element frees its block, and
    // the new one holds its own.
    HeapArray<HeapArray<int>> nested = mint_heap_array_with<HeapArray<int>>(
        alloc, ::foundation::core::HeapCount<HeapArray<int>>::constant<2>(), [alloc](std::size_t) noexcept {
            return mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<4>(), 1);
        });
    nested.set(0, mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<2>(), 8));
    CRUCIBLE_FATAL_INVARIANT(nested.view().get(0).expect("the array holds two elements")->size() == 2);
    CRUCIBLE_FATAL_INVARIANT(*nested.view()
                                  .get(0)
                                  .expect("the array holds two elements")
                                  ->view()
                                  .get(1)
                                  .expect("the inner array holds two elements")
                             == 8);
}

// A set at or past the count ends the process, as an exchange does.
void test_set_past_the_count_aborts(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            HeapArray<int> array = mint_heap_array(::foundation::effects::testing::test().alloc,
                                                   ::foundation::core::HeapCount<int>::constant<2>(), 0);
            array.set(2, 5);
        },
        ::foundation::core::TextView{"foundation: fatal: an exchange at the position 2 of a HeapArray of 2 elements"});
}

// update gives the body a copy of the element and puts the copy back after
// the body.  The door gives the result of the body.
void test_update_puts_the_copy_back() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<std::uint64_t> words =
        mint_heap_array(alloc, ::foundation::core::HeapCount<std::uint64_t>::constant<3>(), std::uint64_t{7});
    std::uint64_t const sum = words.update(1, [](std::uint64_t& word) noexcept {
        word += 5;
        return word;
    });
    CRUCIBLE_FATAL_INVARIANT(sum == 12);
    CRUCIBLE_FATAL_INVARIANT(*words.view().get(0).expect("the array holds three elements") == 7);
    CRUCIBLE_FATAL_INVARIANT(*words.view().get(1).expect("the array holds three elements") == 12);
    CRUCIBLE_FATAL_INVARIANT(*words.view().get(2).expect("the array holds three elements") == 7);

    struct Pair {
        std::uint32_t first = 0;
        std::uint32_t second = 0;
    };
    HeapArray<Pair> pairs =
        mint_heap_array(alloc, ::foundation::core::HeapCount<Pair>::constant<2>(), Pair{.first = 1, .second = 2});
    pairs.update(0, [](Pair& pair) noexcept { pair.second = pair.first + 10; });
    CRUCIBLE_FATAL_INVARIANT(pairs.view().get(0).expect("the array holds two elements")->second == 11);
    CRUCIBLE_FATAL_INVARIANT(pairs.view().get(1).expect("the array holds two elements")->second == 2);
}

// An update at or past the count ends the process before the body runs.
void test_update_past_the_count_aborts(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            HeapArray<int> array = mint_heap_array(::foundation::effects::testing::test().alloc,
                                                   ::foundation::core::HeapCount<int>::constant<2>(), 0);
            array.update(2, [](int& element) noexcept { element = 1; });
        },
        ::foundation::core::TextView{"foundation: fatal: an update at the position 2 of a HeapArray of 2 elements"});
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    test_empty_array();
    test_fill_and_reads();
    test_element_door_writes_in_place();
    test_each_alignment();
    test_sealed_element();
    test_destruction_counts();
    test_equality();
    test_order();
    test_too_long_aborts(test);
    test_heap_count_doors();
    test_try_forms_give_arrays();
    test_try_forms_refuse_counts(test);
    test_fresh_storage_ends_once();
    test_agrees_with_plain_model(test, plan);
    test_with_builds_in_place();
    test_copy_of_view();
    test_copy_of_array();
    test_copy_past_layout_aborts(test);
    test_secret_elements_end();
    test_zeroed();
    test_written();
    test_written_aborts(test);
    test_exchange_moves_in_and_gives_back();
    test_exchange_past_the_count_aborts(test);
    test_exchange_runs_no_assignment();
    test_exchange_of_a_sealed_element();
    test_set_puts_a_value_and_ends_the_old_one();
    test_set_past_the_count_aborts(test);
    test_update_puts_the_copy_back();
    test_update_past_the_count_aborts(test);
    return 0;
}
