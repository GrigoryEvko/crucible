// The compile-time checks of foundation/core/MemoryRuns.h: the arms of a
// constant evaluation, and the elements that each entry takes.

#include <foundation/core/MemoryRuns.h>

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

namespace {

using core::build_fixed_array;
using core::FixedArray;
using core::foreign_first;

enum class Color : std::uint8_t {
    red,
    green,
};

using Ramp = FixedArray<int, 8>;

// The numbers 1 to 8 after a copy of count of them inside of the array.
template <RunRelation Relation, StoreClass Store = StoreClass::by_start_fact>
[[nodiscard]] consteval Ramp ramp_after_copy(std::size_t to, std::size_t from, std::size_t count) noexcept {
    return build_fixed_array<int, 8>([to, from, count](auto run) noexcept {
        int value = 0;
        for (int& element : run) {
            ++value;
            element = value;
        }
        copy_run<Relation, Store>(foreign_first(run) + to, foreign_first(run) + from, count);
    });
}

// A target above, below and at its source, and a target apart from it.
static_assert(ramp_after_copy<RunRelation::may_overlap>(1, 0, 4) == Ramp{1, 1, 2, 3, 4, 6, 7, 8});
static_assert(ramp_after_copy<RunRelation::may_overlap>(0, 1, 4) == Ramp{2, 3, 4, 5, 5, 6, 7, 8});
static_assert(ramp_after_copy<RunRelation::may_overlap>(0, 0, 8) == Ramp{1, 2, 3, 4, 5, 6, 7, 8});
static_assert(ramp_after_copy<RunRelation::apart, StoreClass::past_caches>(4, 0, 4) == Ramp{1, 2, 3, 4, 1, 2, 3, 4});
static_assert(ramp_after_copy<RunRelation::apart>(0, 0, 0) == Ramp{1, 2, 3, 4, 5, 6, 7, 8});

// A copy from one inline variable into the object of another one, whose addresses GCC
// does not compare.
template <RunRelation Relation>
class RampHolder final {
public:
    explicit constexpr RampHolder(Ramp const& source) noexcept { copy_run<Relation>(&held_, &source, 1); }
    [[nodiscard]] constexpr bool holds(Ramp const& wanted) const noexcept { return held_ == wanted; }

private:
    Ramp held_{};
};
inline constexpr Ramp kHeldSource{8, 7, 6, 5, 4, 3, 2, 1};
inline constexpr RampHolder<RunRelation::may_overlap> kOverlapHolder{kHeldSource};
inline constexpr RampHolder<RunRelation::apart> kApartHolder{kHeldSource};
static_assert(kOverlapHolder.holds(kHeldSource) && kApartHolder.holds(kHeldSource));

// A copy of a constant count, and one of no element.
[[nodiscard]] consteval Ramp copy_of(Ramp const& source) noexcept {
    return build_fixed_array<int, 8>([source](auto run) noexcept {
        copy_fixed<8 * sizeof(int), RunRelation::apart>(foreign_first(run), foreign_first(source.view()));
        copy_fixed<0, RunRelation::apart>(foreign_first(run), foreign_first(source.view()) + 1);
    });
}
static_assert(copy_of(Ramp{8, 7, 6, 5, 4, 3, 2, 1}) == Ramp{8, 7, 6, 5, 4, 3, 2, 1});

// A short run of no element, of some and of the most.
[[nodiscard]] consteval Ramp short_copy_of(Ramp const& source, std::size_t count) noexcept {
    return build_fixed_array<int, 8>([source, count](auto run) noexcept {
        copy_short<8, RunRelation::apart>(foreign_first(run), foreign_first(source.view()), count);
    });
}
static_assert(short_copy_of(Ramp{8, 7, 6, 5, 4, 3, 2, 1}, 0) == Ramp{});
static_assert(short_copy_of(Ramp{8, 7, 6, 5, 4, 3, 2, 1}, 3) == Ramp{8, 7, 6, 0, 0, 0, 0, 0});
static_assert(short_copy_of(Ramp{8, 7, 6, 5, 4, 3, 2, 1}, 8) == Ramp{8, 7, 6, 5, 4, 3, 2, 1});

static_assert(build_fixed_array<bool, 3>([](auto run) noexcept { fill_run(foreign_first(run), true, 2); })
              == FixedArray<bool, 3>{true, true, false});
static_assert(build_fixed_array<Color, 2>([](auto run) noexcept {
                  fill_run<StoreClass::past_caches>(foreign_first(run), Color::green, 2);
              })
              == FixedArray<Color, 2>{Color::green, Color::green});
static_assert(build_fixed_array<int, 3>([](auto run) noexcept { fill_word_run(foreign_first(run), 7, 2); })
              == FixedArray<int, 3>{7, 7, 0});

// The compare reads the bytes in the order of their addresses, so the low byte
// of a word comes first.
[[nodiscard]] consteval bool compares_the_bytes() noexcept {
    FixedArray<std::uint32_t, 2> const low{7U, 0x01000002U};
    FixedArray<std::uint32_t, 2> const high{7U, 0x02000001U};
    float const positive = 0.0F;
    float const negative = -0.0F;
    return compare_run(foreign_first(low.view()), foreign_first(high.view()), 1) == 0
        && compare_run(foreign_first(low.view()), foreign_first(high.view()), 2) == 1
        && compare_run(foreign_first(high.view()), foreign_first(low.view()), 2) == -1
        && equal_run(foreign_first(low.view()), foreign_first(high.view()), 1)
        && !equal_run(foreign_first(low.view()), foreign_first(high.view()), 2)
        && equal_fixed<4>(foreign_first(low.view()), foreign_first(high.view()))
        && !equal_fixed<8>(foreign_first(low.view()), foreign_first(high.view()))
        && !equal_run(&positive, &negative, 1);
}
static_assert(compares_the_bytes());

[[nodiscard]] consteval bool reads_the_word_that_it_wrote() noexcept {
    FixedArray<std::byte, 9> const bytes = build_fixed_array<std::byte, 9>([](auto run) noexcept {
        store_word<4>(foreign_first(run) + 1, 0x04030201U);
        store_word<2>(foreign_first(run) + 5, std::uint16_t{0x0605U});
        store_word<1>(foreign_first(run) + 7, std::uint8_t{0x07U});
    });
    return bytes == FixedArray<std::byte, 9>{std::byte{0}, std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4},
                                             std::byte{5}, std::byte{6}, std::byte{7}, std::byte{0}}
        && load_word<8>(foreign_first(bytes.view()) + 1) == 0x0007060504030201ULL
        && load_word<2>(foreign_first(bytes.view()) + 2) == 0x0302U
        && load_word<1>(foreign_first(bytes.view()) + 7) == 0x07U;
}
static_assert(reads_the_word_that_it_wrote());

// The elements of a copy, a compare and a fill.  An element that holds an
// address copies, and no compare and no fill of bytes takes it.  The fixtures
// neg_memory_* of test/foundation/neg show that each entry refuses an element
// outside of its concept.
using core::CompareElement;
using core::detail::ByteCopyElement;
static_assert(ByteCopyElement<int> && CompareElement<int> && !ByteRunElement<int>);
static_assert(ByteCopyElement<int*> && !CompareElement<int*> && !ByteRunElement<int*>);
static_assert(ByteCopyElement<Color> && CompareElement<Color> && ByteRunElement<Color>);
static_assert(ByteCopyElement<float> && CompareElement<float> && !ByteRunElement<float>);

// A fill of words takes an element with the size and the alignment of one word.  A
// pair of words has the size of a wider word and not its alignment.
struct PairOfWords final {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};
struct alignas(8) AlignedPairOfWords final {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};
struct TwoWords final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};
static_assert(WordRunElement<std::uint16_t> && WordRunElement<float> && WordRunElement<double>);
static_assert(WordRunElement<AlignedPairOfWords> && !WordRunElement<PairOfWords> && !WordRunElement<TwoWords>);
static_assert(!WordRunElement<std::uint8_t> && !WordRunElement<Color>);

// Only the end of a batch makes the proof of its fence, and a batch stays in
// its scope.  A holder copies the proof, and no bit copy makes one.
static_assert(!__is_constructible(StoresFenced) && !__is_trivially_copyable(StoresFenced));
static_assert(__is_constructible(StoresFenced, StoresFenced const&));
static_assert(!__is_constructible(StreamBatch, StreamBatch&&) && !__is_assignable(StreamBatch&, StreamBatch&&));
static_assert(__is_same(decltype(static_cast<StreamBatch&&>(*static_cast<StreamBatch*>(nullptr)).end()), StoresFenced));

}  // namespace

}  // namespace foundation::os
