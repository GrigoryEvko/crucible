// The probe of the compile cost of the two constant doors of a Layout,
// Layout::of_array<T, Count>() and Layout::of_bytes<Bytes, Align>() of
// foundation/alloc/Layout.h (test/compile_cost/check_ceilings.py).
//
// The probe asks 4096 constant layouts of each door: 1024 counts of four
// element types, and 1024 sizes at four alignments.  Each ask is one
// constraint and one consteval call with no loop, so the count grows with the
// asks.  The header alone costs 3.6 G instructions, and the 8192 asks about
// 6.7 G, so one ask costs about 0.8 M.  A constraint that walks the bytes, or
// a door that tests each count below its own, costs many times the count.
//
// measured: 10.265 G instructions

#include <foundation/alloc/Layout.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;

struct alignas(64) Line {
    std::uint8_t first = 0;
};

template <std::size_t... Counts>
consteval std::size_t sum_array_bytes(std::index_sequence<Counts...> /*counts*/) noexcept {
    return (...
            + (alloc::Layout::of_array<std::uint8_t, Counts + 1>().bytes().raw()
               + alloc::Layout::of_array<std::uint32_t, Counts + 1>().bytes().raw()
               + alloc::Layout::of_array<std::uint64_t, Counts + 1>().bytes().raw()
               + alloc::Layout::of_array<Line, Counts + 1>().bytes().raw()));
}

template <std::size_t... Sizes>
consteval std::size_t sum_storage_bytes(std::index_sequence<Sizes...> /*sizes*/) noexcept {
    return (...
            + (alloc::Layout::of_bytes<Sizes + 1, 1>().unaligned_storage().bytes().raw()
               + alloc::Layout::of_bytes<Sizes + 1, 16>().unaligned_storage().bytes().raw()
               + alloc::Layout::of_bytes<Sizes + 1, 64>().unaligned_storage().bytes().raw()
               + alloc::Layout::of_bytes<Sizes + 1, 4096>().unaligned_storage().bytes().raw()));
}

// The sum of k * (1 + 4 + 8 + 64) for k from 1 to 1024, and the sum of the
// storage of k bytes at the four alignments.
static_assert(sum_array_bytes(std::make_index_sequence<1024>{}) == 40409600);
static_assert(sum_storage_bytes(std::make_index_sequence<1024>{}) == 10081792);

}  // namespace
