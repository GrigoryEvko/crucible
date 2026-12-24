// Tests of the doors copy and fill of foundation/core/Region.h over a run of a frame.  A
// store fact names the stores of a long run, and each fact gives the same elements.  A fill
// writes its value into each element of its run and into no element beside it.  It takes a
// road by its value, by the width of an element, by its count and by its store fact.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Array.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using ::foundation::core::FixedArray;
using ::foundation::core::HeapArray;
using ::foundation::core::with_mut;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

[[nodiscard]] ::foundation::effects::Alloc allocation() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

// The copy between the frames of two owners with each store fact gives the same
// elements, for a short run and for one of 1 MiB, which stores past the caches
// where the fact names them.  A source of a different count gives LengthMismatch
// and writes nothing.
template <class Fact>
void check_copy_with_fact(::foundation::core::HeapCount<std::uint64_t> count, Fact fact) {
    HeapArray<std::uint64_t> source = ::foundation::core::mint_heap_array_with<std::uint64_t>(
        allocation(), count, [](std::size_t position) noexcept { return std::uint64_t{position} * 7 + 1; });
    HeapArray<std::uint64_t> target = ::foundation::core::mint_heap_array(allocation(), count, std::uint64_t{0});
    source = with_mut(std::move(source), [&target, fact](auto in) noexcept {
        target = with_mut(std::move(target), [&in, fact](auto out) noexcept {
            ::foundation::core::copy(std::move(out), in, fact).expect("the two runs have one count");
        });
        target = with_mut(std::move(target), [&in, fact](auto out) noexcept {
            auto shorter = ::foundation::core::take_window(std::move(out), 0, in.size() - 1).expect("one element less");
            CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::copy(std::move(shorter), in, fact).is_err());
        });
    });
    std::uint64_t expected = 1;
    bool is_each_copied = true;
    for (std::uint64_t const word : target) {
        is_each_copied = is_each_copied && word == expected;
        expected += 7;
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_each_copied);
}

void test_copy_with_each_store_fact() {
    using Count = ::foundation::core::HeapCount<std::uint64_t>;
    check_copy_with_fact(Count::constant<5>(), ::foundation::core::by_start_fact);
    check_copy_with_fact(Count::constant<5>(), ::foundation::core::through_caches);
    check_copy_with_fact(Count::constant<5>(), ::foundation::core::past_caches);
    check_copy_with_fact(Count::constant<131072>(), ::foundation::core::by_start_fact);
    check_copy_with_fact(Count::constant<131072>(), ::foundation::core::through_caches);
    check_copy_with_fact(Count::constant<131072>(), ::foundation::core::past_caches);

    // Two frames of one fixed extent, with a run of more than eight chunks at
    // each level, so the fact names the stores of the copy.
    auto source = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::uint64_t, 512>);
    auto target = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::uint64_t, 512>);
    source.with_mut([](auto out) noexcept { ::foundation::core::fill(std::move(out), std::uint64_t{3}); });
    source.with_mut([&target](auto in) noexcept {
        target.with_mut([&in](auto out) noexcept {
            ::foundation::core::copy(std::move(out), in, ::foundation::core::past_caches);
        });
    });
    for (::foundation::core::Index<512> const position : target.indices()) {
        CRUCIBLE_TEST_ASSERT(kTest, target.read(position) == 3);
    }
}

// The same value, which the compiler does not know.
template <class T>
[[nodiscard, gnu::noipa]] T hide_value(T value) noexcept {
    return value;
}

// fill_window writes value into each element of a window of count elements, and
// into no element before or after it.
template <class T, class FillWindow>
void check_fill_of_window(std::size_t count, T value, FillWindow fill_window) {
    T const background{0x6B};
    HeapArray<T> run = ::foundation::core::mint_heap_array(
        allocation(), ::foundation::core::HeapCount<T>::template constant<300>(), background);
    run = with_mut(std::move(run), [count, fill_window](auto whole) noexcept {
        fill_window(::foundation::core::take_window(std::move(whole), 3, count).expect("the window fits the run"));
    });
    std::size_t position = 0;
    bool is_each_right = true;
    for (T const element : run) {
        bool const is_in_window = position >= 3 && position < 3 + count;
        is_each_right = is_each_right && element == (is_in_window ? value : background);
        ++position;
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_each_right && position == 300);
}

// The fill of an element of T takes each of its roads: a value that only the run
// knows, a known zero, a known value whose bytes are all one byte, a known value
// of different bytes, and a count that GCC knows.
template <class T>
void check_fills_of() {
    static constexpr T each_bit = ::foundation::core::wrapping_narrow<T>(~std::uint64_t{0});
    static constexpr T mixed = ::foundation::core::wrapping_narrow<T>(std::uint64_t{0x0102030405060708});
    for (std::size_t const count : FixedArray<std::size_t, 10>{0, 1, 2, 3, 7, 8, 17, 64, 129, 290}) {
        T const hidden = hide_value(mixed);
        check_fill_of_window<T>(
            count, hidden, [hidden](auto window) noexcept { ::foundation::core::fill(std::move(window), hidden); });
        check_fill_of_window<T>(count, T{0},
                                [](auto window) noexcept { ::foundation::core::fill(std::move(window), T{0}); });
        check_fill_of_window<T>(count, each_bit,
                                [](auto window) noexcept { ::foundation::core::fill(std::move(window), each_bit); });
        check_fill_of_window<T>(count, mixed,
                                [](auto window) noexcept { ::foundation::core::fill(std::move(window), mixed); });
    }
    check_fill_of_window<T>(8, mixed, [](auto window) noexcept {
        ::foundation::core::fill(::foundation::core::take_window<8>(std::move(window), 0).expect("eight elements"),
                                 hide_value(mixed));
    });
    check_fill_of_window<T>(256, mixed, [](auto window) noexcept {
        ::foundation::core::fill(::foundation::core::take_window<256>(std::move(window), 0).expect("256 elements"),
                                 hide_value(mixed));
    });
}

// Elements that are no integer: one of the size and the alignment of a word, one
// of the size of a word with a smaller alignment, and one of two words.
struct alignas(8) AlignedPlace final {
    std::uint32_t row = 0;
    std::uint32_t column = 0;
    [[nodiscard]] friend constexpr bool operator==(AlignedPlace const&, AlignedPlace const&) noexcept = default;
};
struct Place final {
    std::uint32_t row = 0;
    std::uint32_t column = 0;
    [[nodiscard]] friend constexpr bool operator==(Place const&, Place const&) noexcept = default;
};
struct Span final {
    std::uint64_t first = 0;
    std::uint64_t last = 0;
    [[nodiscard]] friend constexpr bool operator==(Span const&, Span const&) noexcept = default;
};

// The fill of such an element, for a value that only the run knows, a known zero
// and a known value.
template <class T>
void check_fills_of_class() {
    static constexpr T mixed{0x01020304U, 0x05060708U};
    for (std::size_t const count : FixedArray<std::size_t, 8>{0, 1, 2, 7, 8, 17, 129, 290}) {
        T const hidden = hide_value(mixed);
        check_fill_of_window<T>(
            count, hidden, [hidden](auto window) noexcept { ::foundation::core::fill(std::move(window), hidden); });
        check_fill_of_window<T>(count, T{},
                                [](auto window) noexcept { ::foundation::core::fill(std::move(window), T{}); });
        check_fill_of_window<T>(count, mixed,
                                [](auto window) noexcept { ::foundation::core::fill(std::move(window), mixed); });
    }
}

// A fill of bytes gives the same bytes with each store fact, for a short run and
// for one of 1 MiB.
template <class Fact>
void check_byte_fill_with_fact(::foundation::core::HeapCount<unsigned char> count, Fact fact) {
    HeapArray<unsigned char> bytes =
        ::foundation::core::mint_heap_array(allocation(), count, static_cast<unsigned char>(1));
    bytes = with_mut(std::move(bytes), [fact](auto whole) noexcept {
        ::foundation::core::fill(std::move(whole), static_cast<unsigned char>(0xC3), fact);
    });
    bool is_each_filled = true;
    for (unsigned char const byte : bytes)
        is_each_filled = is_each_filled && byte == 0xC3;
    CRUCIBLE_TEST_ASSERT(kTest, is_each_filled);
}

void test_fill_takes_each_road() {
    check_fills_of<std::uint8_t>();
    check_fills_of<std::uint16_t>();
    check_fills_of<std::uint32_t>();
    check_fills_of<std::uint64_t>();
    check_fills_of_class<AlignedPlace>();
    check_fills_of_class<Place>();
    check_fills_of_class<Span>();
    using Count = ::foundation::core::HeapCount<unsigned char>;
    check_byte_fill_with_fact(Count::constant<9>(), ::foundation::core::through_caches);
    check_byte_fill_with_fact(Count::constant<9>(), ::foundation::core::past_caches);
    check_byte_fill_with_fact(Count::constant<1048576>(), ::foundation::core::by_start_fact);
    check_byte_fill_with_fact(Count::constant<1048576>(), ::foundation::core::through_caches);
    check_byte_fill_with_fact(Count::constant<1048576>(), ::foundation::core::past_caches);
}

}  // namespace

int main() {
    test_copy_with_each_store_fact();
    test_fill_takes_each_road();
    return 0;
}
