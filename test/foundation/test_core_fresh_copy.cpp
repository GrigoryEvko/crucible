// Tests of the store of one value into a ring cell (foundation/core/FreshCopy.h): the copy
// part by part gives each member of the value, for each shape of a type that the walk of its
// parts knows, and it writes no byte of the cells beside its own.

#include <foundation/core/RingCells.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace core = ::foundation::core;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The parts of a value: words of 8 bytes, words of 4, small ones in one word, and nested ones.
struct Words final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    double third = 0;
    [[nodiscard]] bool operator==(Words const&) const noexcept = default;
};
struct Halves final {
    std::uint32_t first = 0;
    float second = 0;
    std::uint32_t third = 0;
    std::uint32_t fourth = 0;
    [[nodiscard]] bool operator==(Halves const&) const noexcept = default;
};
struct Mixed final {
    std::uint32_t word = 0;
    std::uint16_t half = 0;
    std::uint8_t low = 0;
    std::uint8_t high = 0;
    ::fixy::FixedArray<std::uint8_t, 4> bytes{};
    ::fixy::FixedArray<std::uint16_t, 2> halves{};
    [[nodiscard]] bool operator==(Mixed const&) const noexcept = default;
};
struct Outer final {
    Halves left{};
    Halves right{};
    std::uint64_t last = 0;
    [[nodiscard]] bool operator==(Outer const&) const noexcept = default;
};
struct Base {
    std::uint32_t in_base = 0;
    [[nodiscard]] bool operator==(Base const&) const noexcept = default;
};
struct Derived final : Base {
    std::uint32_t own = 0;
    std::uint32_t tail = 0;
    [[nodiscard]] bool operator==(Derived const&) const noexcept = default;
};
struct Odd final {
    std::uint16_t first = 0;
    std::uint16_t second = 0;
    std::uint16_t third = 0;
    [[nodiscard]] bool operator==(Odd const&) const noexcept = default;
};
struct Bits final {
    std::uint32_t low : 12 = 0;
    std::uint32_t high : 20 = 0;
    std::uint32_t word = 0;
    [[nodiscard]] bool operator==(Bits const&) const noexcept = default;
};
// A class with private parts, as the wrappers of the base have.
class Private final {
    std::uint32_t first_ = 0;
    std::uint32_t second_ = 0;
    std::uint64_t third_ = 0;

public:
    constexpr Private() noexcept = default;
    constexpr Private(std::uint32_t first, std::uint32_t second, std::uint64_t third) noexcept
        : first_{first}, second_{second}, third_{third} {}
    [[nodiscard]] bool operator==(Private const&) const noexcept = default;
};

struct WithOption final {
    std::uint64_t word = 0;
    ::fixy::Option<std::uint64_t> choice{};
    [[nodiscard]] bool operator==(WithOption const&) const noexcept = default;
};

// Stores value between two cells that hold other, and reads the three cells.
template <class T>
void test_the_copy_gives_each_part(T const& value, T const& other) {
    core::RingCells<T, 4> cells{};
    cells.store(::fixy::index<1>(), other);
    cells.store(::fixy::index<3>(), other);
    cells.store(::fixy::index<2>(), value);
    CRUCIBLE_TEST_ASSERT(kTest, cells.load(::fixy::index<2>()) == value);
    CRUCIBLE_TEST_ASSERT(kTest, cells.load(::fixy::index<1>()) == other && cells.load(::fixy::index<3>()) == other);

    core::RingCell<T> cell{};
    cell.store(value);
    CRUCIBLE_TEST_ASSERT(kTest, cell.load() == value);
}

// An array of Count elements, which count up from first.
template <class Element, std::size_t Count>
[[nodiscard]] ::fixy::FixedArray<Element, Count> count_up(std::uint64_t first) {
    ::fixy::FixedArray<Element, Count> elements{};
    for (auto const at : elements.indices())
        elements.set(at, ::fixy::wrapping_narrow<Element>(first + at.raw()));
    return elements;
}
template <class Element, std::size_t Count>
void test_an_array() {
    test_the_copy_gives_each_part(count_up<Element, Count>(1), count_up<Element, Count>(101));
}

void test_classes() {
    Halves const halves{.first = 1, .second = 2.5F, .third = 3, .fourth = 4};
    Halves const others{.first = 11, .second = 12.5F, .third = 13, .fourth = 14};
    test_the_copy_gives_each_part(halves, others);
    test_the_copy_gives_each_part(Words{.first = 1, .second = 2, .third = 3.5},
                                  Words{.first = 11, .second = 12, .third = 13.5});
    test_the_copy_gives_each_part(Outer{.left = halves, .right = others, .last = 9},
                                  Outer{.left = others, .right = halves, .last = 19});
    test_the_copy_gives_each_part(Derived{{.in_base = 1}, 2, 3}, Derived{{.in_base = 11}, 12, 13});
    test_the_copy_gives_each_part(Odd{.first = 1, .second = 2, .third = 3},
                                  Odd{.first = 11, .second = 12, .third = 13});
    test_the_copy_gives_each_part(Bits{.low = 1, .high = 2, .word = 3}, Bits{.low = 11, .high = 12, .word = 13});
    test_the_copy_gives_each_part(Private{1, 2, 3}, Private{11, 12, 13});
    test_the_copy_gives_each_part(Mixed{.word = 1,
                                        .half = 2,
                                        .low = 3,
                                        .high = 4,
                                        .bytes = count_up<std::uint8_t, 4>(5),
                                        .halves = count_up<std::uint16_t, 2>(9)},
                                  Mixed{.word = 11,
                                        .half = 12,
                                        .low = 13,
                                        .high = 14,
                                        .bytes = count_up<std::uint8_t, 4>(15),
                                        .halves = count_up<std::uint16_t, 2>(19)});
}

// A value of one part, and a value of more bytes than the copy takes apart.
void test_other_values() {
    test_the_copy_gives_each_part<std::uint64_t>(1, 2);
    test_the_copy_gives_each_part<std::uint8_t>(3, 4);
    // No copy of bytes writes the tag of a sum.
    test_the_copy_gives_each_part(::fixy::Option<std::uint64_t>::some(std::uint64_t{7}),
                                  ::fixy::Option<std::uint64_t>::some(std::uint64_t{8}));
    test_the_copy_gives_each_part(WithOption{.word = 1, .choice = ::fixy::some(std::uint64_t{2})},
                                  WithOption{.word = 11, .choice = ::fixy::none});
    test_an_array<std::uint64_t, 32>();
}

}  // namespace

int main() {
    test_classes();
    test_an_array<std::uint8_t, 13>();
    test_an_array<std::uint8_t, 32>();
    test_an_array<std::uint32_t, 5>();
    test_an_array<std::uint64_t, 16>();
    test_other_values();
    return 0;
}
