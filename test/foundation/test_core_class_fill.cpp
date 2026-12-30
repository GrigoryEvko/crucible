// Test of the fill of a run with copies of one class, which writes the units of the value
// (build_copies_ of foundation/core/Region.h).  Each door gives each element the value, for a class
// of one word, of more, and of a tail, and it writes no byte beside the run.

#include <foundation/Brand.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Array.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Convert.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <fixy/check/Check.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;
using ::foundation::core::FixedArray;
using ::foundation::core::View;

// A class of Size bytes, whose bytes are all different from the bytes beside them.
template <std::size_t Size>
struct Sized final {
    FixedArray<std::uint8_t, Size> bytes{};

    [[nodiscard]] static Sized make(std::uint8_t first) noexcept {
        return [first]<std::size_t... At>(std::index_sequence<At...> /*places*/) noexcept {
            return Sized{.bytes = FixedArray<std::uint8_t, Size>{
                             ::foundation::core::wrapping_narrow<std::uint8_t>(first + 37U * At)...}};
        }(std::make_index_sequence<Size>{});
    }
    friend bool operator==(Sized const&, Sized const&) = default;
};

// A class of Size bytes with parts of four bytes and of one byte, so a fill writes its units.
template <std::size_t Size>
struct Parts final {
    std::uint32_t head = 0;
    FixedArray<std::uint8_t, Size - 4> tail{};

    [[nodiscard]] static Parts make(std::uint8_t first) noexcept {
        return Parts{.head = 0x01020304U * first, .tail = Sized<Size - 4>::make(first).bytes};
    }
    friend bool operator==(Parts const&, Parts const&) = default;
};

// Members of different widths, as the slot of a trace build has them.
struct Mixed final {
    std::uint64_t bytes = 0;
    std::uint32_t birth = 0xFFFFFFFFU;
    std::uint32_t death = 0xFFFFFFFFU;
    std::int8_t dtype = -1;
    std::uint8_t device = 0;
    std::int8_t index = -1;
    bool is_external = true;
    FixedArray<std::uint8_t, 4> pad{};

    friend bool operator==(Mixed const&, Mixed const&) = default;
};

// Seven bytes with no name stand behind the second member.
struct Padded final {
    std::uint64_t first = 5;
    std::uint8_t second = 7;

    friend bool operator==(Padded const&, Padded const&) = default;
};

// A class with two floats.
struct Scaled final {
    double scale = 0.0;
    float bias = 0.0F;
    std::uint32_t count = 0;
};

template <class T>
void require_each(View<T const> run, std::size_t count, T const& value) noexcept {
    CRUCIBLE_FATAL_INVARIANT(run.size() == count);
    for (T const& element : run) {
        CRUCIBLE_FATAL_INVARIANT(element == value);
    }
}

// The run of an arena stands between two runs of bytes, and the fill changes neither.  A run of
// less than 12 elements and a longer one take different loops (fill_units_).
template <class T>
void test_arena(T const& value) {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    for (std::size_t const count : {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{11},
                                    std::size_t{12}, std::size_t{13}, std::size_t{67}}) {
        ::foundation::core::with_bump_arena(alloc, Bytes{65536}, [alloc, count, &value](auto& arena) noexcept {
            auto const before = arena.array(alloc, std::size_t{64}, std::uint8_t{0xA5});
            auto const run = arena.array(alloc, count, value);
            auto const after = arena.array(alloc, std::size_t{64}, std::uint8_t{0x5A});
            require_each<T>(run.view(), count, value);
            require_each<std::uint8_t>(before.view(), 64, 0xA5);
            require_each<std::uint8_t>(after.view(), 64, 0x5A);
        });
    }
}

// The owner of an epoch arena of a budget of 64 KiB.
struct FillScratch final {
    struct[[= ::foundation::brand::arena_member_brand{}]] Arena final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{65536};
        }
    };
    ::foundation::alloc::EpochArena<Arena> arena = ::foundation::alloc::mint_epoch_arena<Arena>(Bytes{65536});
};

// The run of an epoch stands between two runs of bytes too.
template <class T>
void test_epoch(T const& value) {
    using FillEpoch = ::foundation::alloc::Epoch<::foundation::alloc::EpochOf<FillScratch::Arena>>;
    FillScratch scratch{};
    scratch.arena.with_epoch([&value](FillEpoch& epoch) noexcept {
        ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
        auto const before = epoch.array(alloc, std::size_t{64}, std::uint8_t{0xA5}).expect("the budget holds it");
        auto const run = epoch.array(alloc, std::size_t{41}, value).expect("the budget holds it");
        auto const after = epoch.array(alloc, std::size_t{64}, std::uint8_t{0x5A}).expect("the budget holds it");
        require_each<T>(run.view(), 41, value);
        require_each<std::uint8_t>(before.view(), 64, 0xA5);
        require_each<std::uint8_t>(after.view(), 64, 0x5A);
    });
}

// The two arrays of the heap, and a second fill of a run that holds a value.
template <class T>
void test_heap(T const& value) {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    auto const many =
        ::foundation::core::mint_heap_array(alloc, ::foundation::core::HeapCount<T>::template constant<33>(), value);
    require_each<T>(many.view(), 33, value);
    auto const fixed = ::foundation::core::mint_fixed_heap_array<T, 5>(alloc, value);
    require_each<T>(fixed.view(), 5, value);
}

template <class T>
void test_fill_of_a_run(T const& first, T const& second) {
    FixedArray<T, 21> run{};
    run.fill(first);
    require_each<T>(run.view(), 21, first);
    run.fill(second);
    require_each<T>(run.view(), 21, second);
}

template <std::size_t... Size>
void test_sizes() {
    (test_arena(Sized<Size>::make(std::uint8_t{11})), ...);
    (test_heap(Sized<Size>::make(std::uint8_t{23})), ...);
    (test_fill_of_a_run(Sized<Size>::make(std::uint8_t{31}), Sized<Size>::make(std::uint8_t{47})), ...);
}

template <std::size_t... Size>
void test_parts() {
    (test_arena(Parts<Size>::make(std::uint8_t{17})), ...);
    (test_epoch(Parts<Size>::make(std::uint8_t{19})), ...);
    (test_heap(Parts<Size>::make(std::uint8_t{29})), ...);
    (test_fill_of_a_run(Parts<Size>::make(std::uint8_t{37}), Parts<Size>::make(std::uint8_t{41})), ...);
}

// Each byte of the value is the same, such as the bytes of a zero.
void test_values_of_one_byte() {
    test_arena(Sized<24>{});
    test_heap(Sized<24>{});
    test_arena(Parts<24>{});
    test_heap(Parts<24>{});
    Sized<24> ones{};
    ones.bytes.fill(std::uint8_t{0xFF});
    test_arena(ones);
    test_heap(ones);
}

// Each float of a class arrives with its bits.
void test_floats() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    Scaled const value{.scale = 2.5, .bias = -0.0F, .count = 9};
    auto const run =
        ::foundation::core::mint_heap_array(alloc, ::foundation::core::HeapCount<Scaled>::constant<7>(), value);
    for (Scaled const& element : run) {
        CRUCIBLE_FATAL_INVARIANT(::foundation::core::equal(element.scale, 2.5));
        CRUCIBLE_FATAL_INVARIANT(::foundation::core::equal(element.bias, -0.0F));
        CRUCIBLE_FATAL_INVARIANT(element.count == 9);
    }
}

}  // namespace

int main() {
    test_sizes<1, 7, 8, 9, 12, 16, 23, 40>();
    test_parts<8, 12, 16, 20, 24, 40, 256, 260>();
    test_arena(Sized<255>::make(std::uint8_t{3}));
    test_arena(Mixed{});
    test_epoch(Mixed{});
    test_epoch(Sized<23>::make(std::uint8_t{13}));
    test_epoch(Padded{});
    test_heap(Mixed{.bytes = 9, .birth = 3, .death = 4});
    test_fill_of_a_run(Mixed{}, Mixed{.bytes = 1});
    test_arena(Padded{});
    test_heap(Padded{});
    test_values_of_one_byte();
    test_floats();
    return 0;
}
