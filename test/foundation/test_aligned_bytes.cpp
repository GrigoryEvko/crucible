// Tests of the blocks of foundation/AlignedBytes.h.
//
// mint_aligned_bytes gives an UnwrittenBytes, which has no view.  fill and
// write give the AlignedBytes, and each byte then holds the value of its
// write.  mint_aligned_bytes_zeroed gives an AlignedBytes whose bytes each
// read zero.  The block keeps the alignment of the Layout that the mint got
// at run time, also the alignment of a huge page.  A block has no default
// constructor, so an Option of a block holds no block, with the two words of
// the block, and a count has no zero bytes.  A move gives the block to the
// target.  The doors of a Layout refuse an alignment
// that is not a power of two, so no such request reaches a mint.  The try
// mints give the same blocks, and an AllocError for a layout that the host or
// the ceiling of the fallible doors refuses.

#include <foundation/AlignedBytes.h>

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

#include "limited_child.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

using ::foundation::AlignedBytes;
using ::foundation::mint_aligned_bytes;
using ::foundation::mint_aligned_bytes_zeroed;
using ::foundation::try_mint_aligned_bytes;
using ::foundation::try_mint_aligned_bytes_zeroed;
using ::foundation::UnwrittenBytes;
using ::foundation::alloc::Alignment;
using ::foundation::alloc::BlockBytes;
using ::foundation::alloc::Layout;
using ::foundation::core::ByteCount;
using ::foundation::core::kHugePageBytes;

// The count of Bytes bytes at the alignment Align, a constant of the test.
template <std::size_t Bytes, std::size_t Align>
[[nodiscard]] consteval BlockBytes<Align> bytes_of() noexcept {
    return BlockBytes<Align>::template constant<Bytes>();
}

// The allocation tag passes the gate of the two mints, and a different tag
// does not.
static_assert(::foundation::CanMintAlignedBytes<::foundation::effects::Alloc>);
static_assert(!::foundation::CanMintAlignedBytes<::foundation::effects::IO>);

// The plain mint gives the write-only state, and the zeroed mint gives the
// readable state, each at the alignment of the count.
static_assert(
    std::is_same_v<decltype(mint_aligned_bytes(::foundation::effects::testing::test().alloc, bytes_of<1, 1>())),
                   UnwrittenBytes<1>>);
static_assert(
    std::is_same_v<decltype(mint_aligned_bytes_zeroed(::foundation::effects::testing::test().alloc, bytes_of<1, 64>())),
                   AlignedBytes<64>>);

// True when the first byte of the block is on the alignment Align.
template <std::size_t Align>
[[nodiscard]] bool first_byte_is_aligned(AlignedBytes<Align>& block) noexcept {
    return ::foundation::core::address_of(block.view().get(0).expect("the block holds a byte"))
        .template is_aligned<Align>();
}

// The sum of the bytes of a block.  Complexity: O(size()).
template <std::size_t Align>
[[nodiscard]] std::size_t sum_of(AlignedBytes<Align> const& block) noexcept {
    std::size_t total = 0;
    for (std::uint8_t const byte : block.view()) {
        total += byte;
    }
    return total;
}

using ::foundation::core::Option;

// A block has no default constructor, and no count of bytes is zero, so each
// block that a caller holds came from a mint.  An Option of a block holds no
// block in the two words of the block.  The type gives the alignment.
void test_no_empty_block() {
    static_assert(!std::is_default_constructible_v<UnwrittenBytes<8>> && UnwrittenBytes<8>::alignment() == 8);
    static_assert(!std::is_default_constructible_v<AlignedBytes<256>> && AlignedBytes<256>::alignment() == 256);
    static_assert(sizeof(Option<AlignedBytes<256>>) == sizeof(AlignedBytes<256>));
    static_assert(sizeof(Option<UnwrittenBytes<8>>) == sizeof(UnwrittenBytes<8>));
    CRUCIBLE_FATAL_INVARIANT(BlockBytes<256>::check(0).is_none());

    Option<AlignedBytes<256>> const none_held{};
    CRUCIBLE_FATAL_INVARIANT(none_held.is_none());
    CRUCIBLE_FATAL_INVARIANT(none_held.is_none_or([](AlignedBytes<256> const&) noexcept { return false; }));
}

// The empty value of an Option of a block is the emptied block.  A fill, a
// replace and some() give a full Option, and a take, a move and an rvalue
// match leave the source empty.  An assignment over a full Option gives its
// block back first, and the ASan run finds a block that no door gave back.
void test_option_of_a_block() {
    using Held = Option<AlignedBytes<64>>;
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    auto const size_of = [](AlignedBytes<64> const& block) noexcept { return block.size(); };
    auto const no_size = [] noexcept { return std::size_t{0}; };

    Held held{};
    held.fill(mint_aligned_bytes_zeroed(alloc, bytes_of<100, 64>()));
    CRUCIBLE_FATAL_INVARIANT(held.match(size_of, no_size) == 100);

    Held moved{std::move(held)};
    CRUCIBLE_FATAL_INVARIANT(held.is_none() && moved.match(size_of, no_size) == 100);

    Held old = moved.replace(mint_aligned_bytes_zeroed(alloc, bytes_of<32, 64>()));
    CRUCIBLE_FATAL_INVARIANT(old.match(size_of, no_size) == 100 && moved.match(size_of, no_size) == 32);

    Held taken = moved.take();
    CRUCIBLE_FATAL_INVARIANT(moved.is_none() && taken.match(size_of, no_size) == 32);

    old = Held::some(mint_aligned_bytes_zeroed(alloc, bytes_of<16, 64>()));
    std::size_t const given = std::move(old).match([](AlignedBytes<64> block) noexcept { return block.size(); },
                                                   [] noexcept { return std::size_t{0}; });
    CRUCIBLE_FATAL_INVARIANT(given == 16 && old.is_none());

    AlignedBytes<64> block = std::move(taken).expect("the take gave the block");
    CRUCIBLE_FATAL_INVARIANT(taken.is_none() && block.size() == 32);
    Held again = Held::some(std::move(block));
    Held from_moved = Held::some(std::move(block));
    CRUCIBLE_FATAL_INVARIANT(again.is_some() && from_moved.is_none());

    Option<UnwrittenBytes<64>> unwritten =
        Option<UnwrittenBytes<64>>::some(mint_aligned_bytes(alloc, bytes_of<8, 64>()));
    AlignedBytes<64> const written = std::move(unwritten).expect("the Option holds the block").fill(std::uint8_t{7});
    CRUCIBLE_FATAL_INVARIANT(written.size() == 8 && unwritten.is_none());
}

// The block keeps each alignment of its type, from below the alignment of
// malloc up to a huge page, from each mint.
void test_alignments() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    AlignedBytes small = mint_aligned_bytes(alloc, bytes_of<3, 8>()).fill(std::uint8_t{0});
    CRUCIBLE_FATAL_INVARIANT(small.size() == 3 && small.alignment() == 8);
    CRUCIBLE_FATAL_INVARIANT(first_byte_is_aligned<8>(small));

    AlignedBytes line = mint_aligned_bytes_zeroed(alloc, bytes_of<1000, 256>());
    CRUCIBLE_FATAL_INVARIANT(line.size() == 1000 && line.alignment() == 256);
    CRUCIBLE_FATAL_INVARIANT(first_byte_is_aligned<256>(line));

    AlignedBytes huge = mint_aligned_bytes_zeroed(alloc, bytes_of<kHugePageBytes.raw() + 1, kHugePageBytes.raw()>());
    CRUCIBLE_FATAL_INVARIANT(huge.size() == kHugePageBytes.raw() + 1);
    CRUCIBLE_FATAL_INVARIANT(first_byte_is_aligned<kHugePageBytes.raw()>(huge));

    AlignedBytes written = mint_aligned_bytes(alloc, bytes_of<5, 4096>()).fill(std::uint8_t{1});
    CRUCIBLE_FATAL_INVARIANT(first_byte_is_aligned<4096>(written));
}

// The zeroed mint gives zero in each byte, at each alignment, also for a block
// that the allocator maps new and for a block of its free list that an
// earlier block wrote.
void test_zeroed_mint_reads_zero() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    {
        AlignedBytes dirty = mint_aligned_bytes(alloc, bytes_of<4096, 64>()).fill(std::uint8_t{0xEE});
        CRUCIBLE_FATAL_INVARIANT(sum_of(dirty) == 4096 * std::size_t{0xEE});
    }
    AlignedBytes const small = mint_aligned_bytes_zeroed(alloc, bytes_of<4096, 64>());
    CRUCIBLE_FATAL_INVARIANT(sum_of(small) == 0);
    AlignedBytes const odd = mint_aligned_bytes_zeroed(alloc, bytes_of<17, 8>());
    CRUCIBLE_FATAL_INVARIANT(sum_of(odd) == 0 && odd.view().size() == 17);
    AlignedBytes const large =
        mint_aligned_bytes_zeroed(alloc, bytes_of<std::size_t{33} << 20, kHugePageBytes.raw()>());
    CRUCIBLE_FATAL_INVARIANT(sum_of(large) == 0);
}

// The try forms of the two mints give the block of the plain mint for a small
// count: the zeroed form reads zero, and the unwritten form takes a fill.
void test_try_mints_give_blocks() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    AlignedBytes zeroed = try_mint_aligned_bytes_zeroed(alloc, bytes_of<4096, 64>()).expect("a small block");
    CRUCIBLE_FATAL_INVARIANT(sum_of(zeroed) == 0 && zeroed.alignment() == 64);
    CRUCIBLE_FATAL_INVARIANT(first_byte_is_aligned<64>(zeroed));
    AlignedBytes const filled =
        try_mint_aligned_bytes(alloc, bytes_of<17, 8>()).expect("a small block").fill(std::uint8_t{3});
    CRUCIBLE_FATAL_INVARIANT(sum_of(filled) == 17 * std::size_t{3});
}

// The error of a try mint, or window_full for a mint that gave the block: no
// door gives window_full before the allocator of the base, so no case below
// expects it.
template <class Taken>
[[nodiscard]] ::foundation::alloc::AllocError alloc_error_of(Taken const& taken) noexcept {
    return taken.err().value_or(::foundation::alloc::AllocError::window_full);
}

// Each try mint refuses a count that the host cannot give with an error, in a
// child under an address-space limit (limited_child.h).  The two mints reach
// the refusal of the two doors of foundation/core/Heap.h that can fail, at
// the edge of kMaxBlockBytes, with no call of a detail name.  In a build with
// a sanitizer, the doors give their error only with the option
// allocator_may_return_null=1, which the hook of src/foundation/os/Heap.cpp
// sets.  An environment that sets the option to 0 makes the sanitizer end the
// child, and this test fails.
//   - The pool of the largest plan of a region, 256 GiB at the alignment of a
//     huge page, gives out_of_memory at the limit.
//   - kMaxBlockBytes bytes at the alignment 1 are storage of kMaxBlockBytes
//     bytes, the largest count: the allocator gets it, and the limit refuses
//     it with out_of_memory.  The largest count at the alignment 4096 holds
//     4096 bytes less, the bound of a layout at that alignment.
//   - One byte more, and kMaxBlockBytes at the alignment 4096, are no count,
//     so such a number stops at the check of its count, before a mint.
void test_try_mints_refuse_counts(::fixy::TestRunnerCtx const& test) {
    using ::foundation::alloc::AllocError;
    using ::foundation::alloc::kMaxBlockBytes;
    BlockBytes<kHugePageBytes.raw()> const pool = bytes_of<std::size_t{256} << 30, kHugePageBytes.raw()>();
    BlockBytes<1> const largest = bytes_of<kMaxBlockBytes, 1>();
    BlockBytes<4096> const largest_paged = bytes_of<kMaxBlockBytes - 4096, 4096>();
    ::crucible::test::require_clean_exit(
        test, ::crucible::test::run_under_limit(test, [&test, pool, largest, largest_paged] noexcept {
            ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
            AllocError const unwritten_pool = alloc_error_of(try_mint_aligned_bytes(alloc, pool));
            AllocError const zeroed_pool = alloc_error_of(try_mint_aligned_bytes_zeroed(alloc, pool));
            AllocError const unwritten_largest = alloc_error_of(try_mint_aligned_bytes(alloc, largest));
            AllocError const zeroed_largest = alloc_error_of(try_mint_aligned_bytes_zeroed(alloc, largest));
            AllocError const unwritten_paged = alloc_error_of(try_mint_aligned_bytes(alloc, largest_paged));
            CRUCIBLE_TEST_ASSERT(test, unwritten_pool == AllocError::out_of_memory);
            CRUCIBLE_TEST_ASSERT(test, zeroed_pool == AllocError::out_of_memory);
            CRUCIBLE_TEST_ASSERT(test, unwritten_largest == AllocError::out_of_memory);
            CRUCIBLE_TEST_ASSERT(test, zeroed_largest == AllocError::out_of_memory);
            CRUCIBLE_TEST_ASSERT(test, unwritten_paged == AllocError::out_of_memory);
        }));
    CRUCIBLE_TEST_ASSERT(test, BlockBytes<1>::check(kMaxBlockBytes + 1).is_none());
    CRUCIBLE_TEST_ASSERT(test, BlockBytes<4096>::check(kMaxBlockBytes).is_none());
}

// fill writes its value into each byte, and the const View reads them.  A
// write through the View of the AlignedBytes reaches the byte.
void test_fill_reaches_each_byte() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    AlignedBytes block = mint_aligned_bytes(alloc, bytes_of<4096 + 17, 64>()).fill(std::uint8_t{0xCD});
    *block.view().get(4096 + 16).expect("the last byte") = 7;
    AlignedBytes<64> const& read_only = block;
    CRUCIBLE_FATAL_INVARIANT(sum_of(read_only) == (4096 + 16) * std::size_t{0xCD} + 7);
    CRUCIBLE_FATAL_INVARIANT(!read_only.view().get(4096 + 17).is_some());
}

// write lends a WriteLease that writes the bytes in order, and the block then
// holds them.
void test_write_in_order() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    UnwrittenBytes unwritten = mint_aligned_bytes(alloc, bytes_of<6, 16>());
    AlignedBytes const block =
        std::move(unwritten).write([](::foundation::core::WriteLease<std::uint8_t>& lease) noexcept {
            lease.put(std::uint8_t{1});
            lease.put(std::uint8_t{2});
            ::foundation::core::FixedArray<std::uint8_t, 4> const rest{3, 4, 5, 6};
            lease.put_run(rest.view());
        });
    CRUCIBLE_FATAL_INVARIANT(unwritten.size() == 0);
    CRUCIBLE_FATAL_INVARIANT(block.size() == 6 && sum_of(block) == 21);
    CRUCIBLE_FATAL_INVARIANT(*block.view().get(5).expect("the last byte") == 6);
}

// A move gives the block to the target and leaves the source empty.  A move
// assignment gives the old block of the target back first.
void test_move() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    AlignedBytes first = mint_aligned_bytes_zeroed(alloc, bytes_of<512, 256>());
    *first.view().get(0).expect("the first byte") = 42;
    AlignedBytes second{std::move(first)};
    CRUCIBLE_FATAL_INVARIANT(first.size() == 0 && first.view().size() == 0);
    CRUCIBLE_FATAL_INVARIANT(second.size() == 512 && second.alignment() == 256);
    CRUCIBLE_FATAL_INVARIANT(*second.view().get(0).expect("the first byte") == 42);

    AlignedBytes third = mint_aligned_bytes_zeroed(alloc, bytes_of<64, 256>());
    third = std::move(second);
    CRUCIBLE_FATAL_INVARIANT(second.size() == 0);
    CRUCIBLE_FATAL_INVARIANT(third.size() == 512 && *third.view().get(0).expect("the first byte") == 42);
    third.reset();
    CRUCIBLE_FATAL_INVARIANT(third.size() == 0 && third.view().size() == 0);

    UnwrittenBytes unwritten = mint_aligned_bytes(alloc, bytes_of<128, 64>());
    UnwrittenBytes taken{std::move(unwritten)};
    CRUCIBLE_FATAL_INVARIANT(unwritten.size() == 0 && taken.size() == 128 && taken.alignment() == 64);
    taken = mint_aligned_bytes(alloc, bytes_of<32, 64>());
    CRUCIBLE_FATAL_INVARIANT(taken.size() == 32);
}

// An owner of a block of a run-time alignment holds no byte before it takes a
// block.  A move leaves each byte at its address.  The end gives the block back
// with the bytes of the alignment of its mint: the count of 3 MiB rounds up to 4 MiB
// at 2 MiB only, and a build with a sanitizer compares the bytes with those of the
// mint.
void test_block_of_a_run_time_alignment() {
    using Block = ::foundation::AnyAlignedBytes<256>;
    constexpr std::size_t kLargeCount = std::size_t{3} << 20;
    auto const address_of_first = [](Block const& block) noexcept {
        return ::foundation::core::address_of(block.view().get(0).expect("the block holds a byte"));
    };
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    Block held{};
    CRUCIBLE_FATAL_INVARIANT(held.view().size() == 0);

    AlignedBytes small = mint_aligned_bytes_zeroed(alloc, bytes_of<1000, 256>());
    *small.view().get(999).expect("the last byte") = 7;
    held = Block{std::move(small)};
    CRUCIBLE_FATAL_INVARIANT(held.view().size() == 1000 && *held.view().get(999).expect("the last byte") == 7);

    held = Block{mint_aligned_bytes_zeroed(alloc, bytes_of<kLargeCount, kHugePageBytes.raw()>())};
    auto const first = address_of_first(held);
    CRUCIBLE_FATAL_INVARIANT(held.view().size() == kLargeCount && first.is_aligned<kHugePageBytes.raw()>());
    Block taken{std::move(held)};
    CRUCIBLE_FATAL_INVARIANT(held.view().size() == 0);
    CRUCIBLE_FATAL_INVARIANT(taken.view().size() == kLargeCount && address_of_first(taken) == first);
}

// A recounted block stays at its address and keeps the bytes of its storage.  A shorter
// count hides the bytes past it, and a longer one gives zero there, never the bytes that the
// storage still holds.  The alignment of its first byte comes from the address alone.
void test_recounted_block() {
    using Block = ::foundation::AnyAlignedBytes<64>;
    auto const holds = [](Block const& block, std::size_t start, std::uint8_t value) noexcept {
        return block.view()
            .window(start, block.view().size() - start)
            .expect("the start is inside the block")
            .walk()
            .all_of([value](std::uint8_t const& byte) noexcept { return byte == value; });
    };
    Block block{mint_aligned_bytes(::foundation::effects::testing::test().alloc, bytes_of<100, 256>()).fill(7)};
    CRUCIBLE_FATAL_INVARIANT(block.storage_bytes() == ByteCount{256} && block.is_aligned<256>());
    auto const first = ::foundation::core::address_of(block.view().get(0).expect("the block holds a byte"));

    block = std::move(block).recounted(ByteCount{40});
    CRUCIBLE_FATAL_INVARIANT(block.view().size() == 40 && block.storage_bytes() == ByteCount{256}
                             && holds(block, 0, 7));
    block = std::move(block).recounted(ByteCount{256});
    CRUCIBLE_FATAL_INVARIANT(block.view().size() == 256 && holds(block, 40, 0));
    CRUCIBLE_FATAL_INVARIANT(::foundation::core::address_of(block.view().get(0).expect("the block holds a byte"))
                             == first);
    block = std::move(block).recounted(ByteCount{40});
    CRUCIBLE_FATAL_INVARIANT(holds(block, 0, 7));

    // No block has storage of no byte, which is on no alignment and on no node.
    Block const none = Block{}.recounted(ByteCount{0});
    CRUCIBLE_FATAL_INVARIANT(none.view().size() == 0 && none.storage_bytes() == ByteCount{0});
    CRUCIBLE_FATAL_INVARIANT(!none.is_aligned<64>() && !none.is_on_near_node());
}

// The doors of a Layout refuse an alignment that is not a power of two, and
// a size whose round up to the alignment passes the largest object, with an
// error.  So no such request reaches a mint, and the process goes on.
void test_layouts_refuse_bad_requests() {
    CRUCIBLE_FATAL_INVARIANT(::foundation::alloc::mint_alignment(ByteCount{24}).is_err());
    CRUCIBLE_FATAL_INVARIANT(::foundation::alloc::mint_alignment(ByteCount{0}).is_err());
    CRUCIBLE_FATAL_INVARIANT(::foundation::alloc::mint_layout(ByteCount{~std::size_t{0}}, Alignment{64}).is_err());
}

using ::foundation::ByteWindow;
using ::foundation::WindowRefusal;
using ::foundation::with_mut_windows;
using ::foundation::core::FixedList;
using ::foundation::core::side_as;

using Start = ::foundation::core::side::WindowStart;
using Length = ::foundation::core::side::WindowLength;

// The list of the windows, in their order.
template <class... Windows>
    requires(std::is_same_v<Windows, ByteWindow> && ...)
[[nodiscard]] FixedList<ByteWindow, sizeof...(Windows)> make_windows(Windows... windows) noexcept {
    FixedList<ByteWindow, sizeof...(Windows)> list{};
    (static_cast<void>(list.append(windows).expect("the list holds each window")), ...);
    return list;
}

// The windows of the tests: the bytes [start, start + length) of a block.
constexpr ByteWindow kFirst16{side_as<Start>(ByteCount{0}), side_as<Length>(ByteCount{16})};
constexpr ByteWindow kAt8Of16{side_as<Start>(ByteCount{8}), side_as<Length>(ByteCount{16})};
constexpr ByteWindow kAt16Of16{side_as<Start>(ByteCount{16}), side_as<Length>(ByteCount{16})};
constexpr ByteWindow kAt32Of16{side_as<Start>(ByteCount{32}), side_as<Length>(ByteCount{16})};
constexpr ByteWindow kAt64Of16{side_as<Start>(ByteCount{64}), side_as<Length>(ByteCount{16})};
constexpr ByteWindow kAt64Of32{side_as<Start>(ByteCount{64}), side_as<Length>(ByteCount{32})};
constexpr ByteWindow kFirst36{side_as<Start>(ByteCount{0}), side_as<Length>(ByteCount{36})};
constexpr ByteWindow kAt240Of32{side_as<Start>(ByteCount{240}), side_as<Length>(ByteCount{32})};
constexpr ByteWindow kAt2Of4{side_as<Start>(ByteCount{2}), side_as<Length>(ByteCount{4})};
constexpr ByteWindow kFirst6{side_as<Start>(ByteCount{0}), side_as<Length>(ByteCount{6})};
constexpr ByteWindow kAt8Empty{side_as<Start>(ByteCount{8}), side_as<Length>(ByteCount{0})};

// Lends the windows of a block to body through the frame door, puts the block
// back in its name, and gives the Result.
template <class T, class Windows, class Body, std::size_t Align>
[[nodiscard]] auto lend_windows(AlignedBytes<Align>& block, Windows const& windows, Body&& body) noexcept {
    auto [result, back] = with_mut_windows<T>(std::move(block), windows, static_cast<Body&&>(body));
    block = std::move(back);
    return std::move(result);
}

// The door lends one ViewMut for each window, in the order of the windows,
// and each ViewMut writes only the bytes of its window.  A second call reads
// the values back.  A body that gives void gives Unit.
void test_windows_lend_disjoint_views() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    AlignedBytes block = mint_aligned_bytes_zeroed(alloc, bytes_of<256, 64>());
    FixedList<ByteWindow, 2> const windows = make_windows(kFirst16, kAt64Of32);
    auto const written = lend_windows<float>(block, windows, [](auto& views) noexcept {
        float value = 1.5f;
        std::size_t count = 0;
        std::move(views).drain([&value, &count](auto view) noexcept {
            for (float& element : view) {
                element = value;
                ++count;
            }
            value += 1.0f;
        });
        return count;
    });
    CRUCIBLE_FATAL_INVARIANT(written.is_ok_and([](std::size_t const& count) noexcept { return count == 12; }));
    auto const matched = lend_windows<float>(block, windows, [](auto& views) noexcept {
        using ::foundation::core::bit_cast;
        float expected = 1.5f;
        std::size_t count = 0;
        for (auto const& view : views) {
            for (float const& element : view) {
                count += bit_cast<std::uint32_t>(element) == bit_cast<std::uint32_t>(expected) ? 1u : 0u;
            }
            expected += 1.0f;
        }
        return count;
    });
    CRUCIBLE_FATAL_INVARIANT(matched.is_ok_and([](std::size_t const& count) noexcept { return count == 12; }));
    AlignedBytes<64> const& reader = block;
    std::size_t nonzero_between = 0;
    for (std::uint8_t const byte : reader.view().window(16, 48).expect("the gap between the windows fits")) {
        nonzero_between += byte != 0 ? 1u : 0u;
    }
    CRUCIBLE_FATAL_INVARIANT(nonzero_between == 0);
    auto const empty = lend_windows<float>(block, windows, [](auto&) noexcept {});
    CRUCIBLE_FATAL_INVARIANT(empty.is_ok());
}

// The door of an Option of a block lends the windows of a full Option as the
// door of the block does.  An empty Option lends them as a block of no byte:
// a window that holds an element gives outside_block, and body runs when no
// window holds one.  The door gives the Option back.
void test_windows_of_an_option() {
    using Held = Option<AlignedBytes<64>>;
    auto const alloc = ::foundation::effects::testing::test().alloc;
    FixedList<ByteWindow, 2> const windows = make_windows(kFirst16, kAt64Of32);
    auto const count_elements = [](auto& views) noexcept {
        std::size_t count = 0;
        for (auto const& view : views) {
            count += view.size();
        }
        return count;
    };
    auto const is_twelve = [](std::size_t const& count) noexcept { return count == 12; };
    auto [full, full_back] = with_mut_windows<float>(Held::some(mint_aligned_bytes_zeroed(alloc, bytes_of<256, 64>())),
                                                     windows, count_elements);
    CRUCIBLE_FATAL_INVARIANT(full.is_ok_and(is_twelve));
    CRUCIBLE_FATAL_INVARIANT(
        full_back.is_some_and([](AlignedBytes<64> const& block) noexcept { return block.size() == 256; }));

    auto [refused, refused_back] = with_mut_windows<float>(Held{}, windows, count_elements);
    CRUCIBLE_FATAL_INVARIANT(refused.is_err_and(
        [](WindowRefusal const& refusal) noexcept { return refusal == WindowRefusal::outside_block; }));
    CRUCIBLE_FATAL_INVARIANT(refused_back.is_none());

    constexpr ByteWindow kFirstEmpty{side_as<Start>(ByteCount{0}), side_as<Length>(ByteCount{0})};
    FixedList<ByteWindow, 1> const no_element = make_windows(kFirstEmpty);
    auto [counted, counted_back] = with_mut_windows<float>(Held{}, no_element, count_elements);
    CRUCIBLE_FATAL_INVARIANT(counted.is_ok_and([](std::size_t const& count) noexcept { return count == 0; }));
    CRUCIBLE_FATAL_INVARIANT(counted_back.is_none());
}

// A body that opens a second frame of the name of its block finds the block
// in the frame of the first door.  So the second door refuses each window that
// holds an element, and its body does not run.  The block comes back with its
// bytes, and a View of the bytes that the caller made before the frame reads
// them in the body.
void test_nested_windows_find_no_block() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    AlignedBytes block = mint_aligned_bytes_zeroed(alloc, bytes_of<256, 64>());
    FixedList<ByteWindow, 2> const windows = make_windows(kFirst16, kAt64Of32);
    ::foundation::core::View<std::uint8_t const> const before = block.view();
    int inner_runs = 0;
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[body-reads-bytes](stale-borrow): the body reads the bytes of its block through a View from before the frame.  The first frame owns the block until the body returns, so the block lives through the read")
    auto [outer, back] = with_mut_windows<float>(
        std::move(block), windows, [&block, &windows, &inner_runs, before](auto& views) noexcept {
            auto [inner, inner_back] =
                with_mut_windows<float>(std::move(block), windows, [&inner_runs](auto&) noexcept { ++inner_runs; });
            block = std::move(inner_back);
            bool const is_refused = inner.match(
                [](::foundation::core::Unit const&) noexcept { return false; },
                [](WindowRefusal const& refusal) noexcept { return refusal == WindowRefusal::outside_block; });
            std::move(views).drain([](auto view) noexcept {
                for (float& element : view)
                    element = 1.5f;
            });
            bool const is_written =
                before.window<4>(0).expect("four bytes fit").at(::foundation::core::index<3>()) != 0;
            return is_refused && is_written;
        });
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    CRUCIBLE_FATAL_INVARIANT(outer.is_ok_and([](bool const& is_held) noexcept { return is_held; }));
    CRUCIBLE_FATAL_INVARIANT(inner_runs == 0 && block.size() == 0 && back.size() == 256);
}

// A keyed block holds its own key and lends its windows in place, also after a
// refused window.  The static form lends one ViewMut for each window as an
// argument, and the read door lends the View of the const bytes.
void test_keyed_windows() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto block = ::foundation::core::mint_keyed(::foundation::keyed_bytes_owner,
                                                mint_aligned_bytes_zeroed(alloc, bytes_of<256, 64>()));
    CRUCIBLE_FATAL_INVARIANT(block.size() == 256 && block.alignment() == 64);
    FixedList<ByteWindow, 2> const windows = make_windows(kFirst16, kAt64Of32);
    auto const written = block.with_mut_windows<float>(windows, [](auto& views) noexcept {
        std::size_t count = 0;
        std::move(views).drain([&count](auto view) noexcept {
            for (float& element : view) {
                element = 2.0f;
                ++count;
            }
        });
        return count;
    });
    CRUCIBLE_FATAL_INVARIANT(written.is_ok_and([](std::size_t const& count) noexcept { return count == 12; }));
    auto const refused = block.with_mut_windows<float>(make_windows(kFirst16, kAt8Of16), [](auto&) noexcept {});
    CRUCIBLE_FATAL_INVARIANT(refused.is_err());
    auto const lent = block.with_mut_windows<float>(windows, [](auto& views) noexcept {
        std::size_t count = 0;
        for (auto const& view : views) {
            for (float const element : view) {
                count += ::foundation::core::bit_cast<std::uint32_t>(element)
                              == ::foundation::core::bit_cast<std::uint32_t>(2.0f)
                           ? 1u
                           : 0u;
            }
        }
        return count;
    });
    CRUCIBLE_FATAL_INVARIANT(lent.is_ok_and([](std::size_t const& count) noexcept { return count == 12; }));
    ::foundation::core::FixedArray<ByteWindow, 2> const fixed{kFirst16, kAt64Of32};
    auto const sizes = block.with_mut_windows<float>(
        fixed, [](auto first, auto second) noexcept { return first.size() + second.size(); });
    CRUCIBLE_FATAL_INVARIANT(sizes.is_ok_and([](std::size_t const& count) noexcept { return count == 12; }));
    std::size_t const nonzero_between =
        block.with_view([](::foundation::core::View<std::uint8_t const> bytes) noexcept {
            std::size_t count = 0;
            for (std::uint8_t const byte : bytes.window(16, 48).expect("the gap between the windows fits")) {
                count += byte != 0 ? 1u : 0u;
            }
            return count;
        });
    CRUCIBLE_FATAL_INVARIANT(nonzero_between == 0);
}

// Each refused window gives its kind, and the body does not run.  A window
// of no byte shares no byte with a second window.
void test_windows_refusals() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    AlignedBytes block = mint_aligned_bytes_zeroed(alloc, bytes_of<256, 64>());
    int runs = 0;
    auto const refusal_of = [&block, &runs](FixedList<ByteWindow, 2> const& windows) noexcept {
        return lend_windows<float>(block, windows, [&runs](auto&) noexcept { ++runs; })
            .err()
            .expect("the door refuses the windows");
    };
    CRUCIBLE_FATAL_INVARIANT(refusal_of(make_windows(kFirst16, kAt240Of32)) == WindowRefusal::outside_block);
    CRUCIBLE_FATAL_INVARIANT(refusal_of(make_windows(kAt2Of4, kAt64Of16)) == WindowRefusal::misaligned);
    CRUCIBLE_FATAL_INVARIANT(refusal_of(make_windows(kFirst6, kAt64Of16)) == WindowRefusal::partial_element);
    CRUCIBLE_FATAL_INVARIANT(refusal_of(make_windows(kFirst16, kAt8Of16)) == WindowRefusal::overlap);
    CRUCIBLE_FATAL_INVARIANT(refusal_of(make_windows(kAt32Of16, kFirst36)) == WindowRefusal::overlap);
    CRUCIBLE_FATAL_INVARIANT(runs == 0);
    auto const touching =
        lend_windows<float>(block, make_windows(kFirst16, kAt16Of16), [&runs](auto&) noexcept { ++runs; });
    auto const nothing =
        lend_windows<float>(block, make_windows(kAt8Empty, kFirst16), [&runs](auto&) noexcept { ++runs; });
    CRUCIBLE_FATAL_INVARIANT(touching.is_ok() && nothing.is_ok() && runs == 2);
}

using ::foundation::core::FixedArray;

// The count of the elements of the views of a call, or 1000 plus the
// refusal of the call, so the results of the two doors compare as numbers.
template <class Given>
[[nodiscard]] std::size_t code_of(Given const& given) noexcept {
    return given.match(
        [](std::size_t const& count) noexcept { return count; },
        [](WindowRefusal const& refusal) noexcept { return std::size_t{1000} + static_cast<std::size_t>(refusal); });
}

// The door of a static count gives the count or the refusal that the door
// of a list gives for the same windows.  Its body gets one ViewMut for each
// window, in the order of the windows, and each writes only its window.
void test_static_windows_agree_with_the_list() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    AlignedBytes block = mint_aligned_bytes_zeroed(alloc, bytes_of<256, 64>());
    FixedArray<FixedArray<ByteWindow, 2>, 8> const pairs{
        FixedArray<ByteWindow, 2>{kFirst16, kAt64Of32}, FixedArray<ByteWindow, 2>{kFirst16, kAt240Of32},
        FixedArray<ByteWindow, 2>{kAt2Of4, kAt64Of16},  FixedArray<ByteWindow, 2>{kFirst6, kAt64Of16},
        FixedArray<ByteWindow, 2>{kFirst16, kAt8Of16},  FixedArray<ByteWindow, 2>{kAt32Of16, kFirst36},
        FixedArray<ByteWindow, 2>{kFirst16, kAt16Of16}, FixedArray<ByteWindow, 2>{kAt8Empty, kFirst16}};
    for (FixedArray<ByteWindow, 2> const& pair : pairs) {
        auto const listed = lend_windows<float>(
            block, make_windows(pair.at(::foundation::core::index<0>()), pair.at(::foundation::core::index<1>())),
            [](auto& views) noexcept {
                std::size_t count = 0;
                for (auto const& view : views)
                    count += view.size();
                return count;
            });
        auto const fixed = lend_windows<float>(
            block, pair, [](auto first, auto second) noexcept { return first.size() + second.size(); });
        CRUCIBLE_FATAL_INVARIANT(code_of(listed) == code_of(fixed));
    }

    auto const written = lend_windows<float>(block, FixedArray<ByteWindow, 2>{kFirst16, kAt64Of32},
                                             [](auto first, auto second) noexcept {
                                                 for (float& element : first)
                                                     element = 1.5f;
                                                 for (float& element : second)
                                                     element = 2.5f;
                                             });
    CRUCIBLE_FATAL_INVARIANT(written.is_ok());
    auto const matched = lend_windows<float>(block, make_windows(kFirst16, kAt64Of32), [](auto& views) noexcept {
        using ::foundation::core::bit_cast;
        float expected = 1.5f;
        std::size_t count = 0;
        for (auto const& view : views) {
            for (float const& element : view) {
                count += bit_cast<std::uint32_t>(element) == bit_cast<std::uint32_t>(expected) ? 1u : 0u;
            }
            expected += 1.0f;
        }
        return count;
    });
    CRUCIBLE_FATAL_INVARIANT(matched.is_ok_and([](std::size_t const& count) noexcept { return count == 12; }));

    auto const one = lend_windows<float>(block, FixedArray<ByteWindow, 1>{kAt32Of16},
                                         [](auto only) noexcept { return only.size(); });
    auto const three = lend_windows<float>(
        block, FixedArray<ByteWindow, 3>{kFirst16, kAt32Of16, kAt64Of32},
        [](auto first, auto second, auto third) noexcept { return first.size() + second.size() + third.size(); });
    auto const three_overlap = lend_windows<float>(block, FixedArray<ByteWindow, 3>{kFirst16, kAt64Of32, kAt8Of16},
                                                   [](auto, auto, auto) noexcept {});
    CRUCIBLE_FATAL_INVARIANT(code_of(one) == 4 && code_of(three) == 16);
    CRUCIBLE_FATAL_INVARIANT(
        three_overlap.match([](::foundation::core::Unit const&) noexcept { return false; },
                            [](WindowRefusal const& refusal) noexcept { return refusal == WindowRefusal::overlap; }));
}

// Two elements whose size is not their alignment: two words, and three words, which
// is no power of two.
struct TwoWords final {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};
struct ThreeWords final {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    std::uint32_t third = 0;
};
[[nodiscard]] std::uint32_t first_word(std::uint32_t word) noexcept { return word; }
[[nodiscard]] std::uint32_t first_word(TwoWords const& words) noexcept { return words.first; }
[[nodiscard]] std::uint32_t first_word(ThreeWords const& words) noexcept { return words.first; }

// The bytes of the runs of the model, and the byte of its run where the first byte
// of a run has no alignment for a word.
constexpr std::size_t kModelBytes = 72;
constexpr std::size_t kLooseFirstByte = 2;

// The code of the answer that the text of the door states for the windows, with no
// use of an order: the refusal of the first window that does not fit, then overlap
// when a byte has two holders, and else the count of the elements.
template <class T>
[[nodiscard]] std::size_t code_by_the_text(FixedList<ByteWindow, 3> const& windows, std::size_t first_byte) noexcept {
    auto const refused = [](WindowRefusal refusal) noexcept {
        return std::size_t{1000} + static_cast<std::size_t>(refusal);
    };
    std::size_t count = 0;
    for (ByteWindow const& window : windows) {
        std::size_t const start = window.start().raw();
        std::size_t const length = window.length().raw();
        if (start > kModelBytes || length > kModelBytes - start) return refused(WindowRefusal::outside_block);
        if (length % sizeof(T) != 0) return refused(WindowRefusal::partial_element);
        if ((first_byte + start) % alignof(T) != 0) return refused(WindowRefusal::misaligned);
        count += length / sizeof(T);
    }
    for (std::size_t byte = 0; byte != kModelBytes; ++byte) {
        int holders = 0;
        for (ByteWindow const& window : windows) {
            holders += window.start().raw() <= byte && byte - window.start().raw() < window.length().raw() ? 1 : 0;
        }
        if (holders > 1) return refused(WindowRefusal::overlap);
    }
    return count;
}

// The code of the answer of the door of a ViewMut over a run of the model.  Each
// byte of the run holds its position, so the first word of a view names the start of
// its window, and a view at a wrong place gives a code of its own.
using ModelStorage = ::foundation::core::HeapArray<std::uint8_t, ::foundation::core::Alloc, 64>;
template <class T>
[[nodiscard]] std::size_t code_of_the_door(ModelStorage& storage, FixedList<ByteWindow, 3> const& windows,
                                           std::size_t first_byte) noexcept {
    auto [code, back] = ::foundation::core::with_mut(std::move(storage), [&windows, first_byte](auto whole) noexcept {
        auto run = ::foundation::core::take_window(std::move(whole), first_byte, kModelBytes)
                       .expect("the storage holds the run at each first byte");
        std::uint8_t position = 0;
        for (std::uint8_t& byte : run) {
            byte = position++;
        }
        auto const answer = with_mut_windows<T>(std::move(run), windows, [&windows](auto& views) noexcept {
            std::size_t count = 0;
            std::size_t place = 0;
            for (auto const& view : views) {
                std::size_t const start = windows.get(place).expect("each view has its window")->start().raw();
                bool const is_in_place = view.get(0).match(
                    [start](auto element) noexcept { return (first_word(*element) & 0xFFu) == start; },
                    [] noexcept { return true; });
                count += is_in_place ? view.size() : std::size_t{5000};
                ++place;
            }
            return place == windows.size() ? count : std::size_t{6000};
        });
        return code_of(answer);
    });
    storage = std::move(back);
    return code;
}

// The door gives the answer of the text for each list of one to three windows of a
// set: starts and lengths inside the run, at its end, past it, and where a sum wraps
// 64 bits.  The rising lists take the pass of the door, and each other list takes its
// finder, so the two agree with the text and with each other.
template <class T>
void check_door_against_the_text(ModelStorage& storage, std::size_t first_byte) noexcept {
    constexpr std::size_t kHalf = std::size_t{1} << 63;
    constexpr std::size_t kLast = ~std::size_t{0} - 3;
    FixedArray<std::size_t, 12> const starts{0, 2, 4, 8, 12, 24, 60, 64, 72, 76, kHalf, kLast};
    FixedArray<std::size_t, 9> const lengths{0, 4, 6, 8, 12, 24, 72, kHalf, kLast};
    auto const window_at = [&starts, &lengths](std::size_t pick) noexcept {
        return ByteWindow{
            side_as<Start>(ByteCount{*starts.get(pick / lengths.size()).expect("the pick names a start")}),
            side_as<Length>(ByteCount{*lengths.get(pick % lengths.size()).expect("the pick names a length")})};
    };
    std::size_t const picks = starts.size() * lengths.size();
    auto const check = [&storage, first_byte](FixedList<ByteWindow, 3> const& windows) noexcept {
        CRUCIBLE_FATAL_INVARIANT(code_of_the_door<T>(storage, windows, first_byte)
                                 == code_by_the_text<T>(windows, first_byte));
    };
    for (std::size_t first = 0; first != picks; ++first) {
        FixedList<ByteWindow, 3> one{};
        static_cast<void>(one.append(window_at(first)).expect("the list has room"));
        check(one);
        for (std::size_t second = 0; second != picks; ++second) {
            FixedList<ByteWindow, 3> two = one;
            static_cast<void>(two.append(window_at(second)).expect("the list has room"));
            check(two);
            // Each seventh pair takes a third window, so the lists of three reach each
            // start and each length and the test stays short.
            if ((first + second) % 7 != 0) continue;
            for (std::size_t third = second % 5; third < picks; third += 5) {
                FixedList<ByteWindow, 3> three = two;
                static_cast<void>(three.append(window_at(third)).expect("the list has room"));
                check(three);
            }
        }
    }
}

void test_windows_of_a_view_agree_with_the_text() {
    ModelStorage storage = ::foundation::core::mint_heap_array(
        ::foundation::effects::testing::test().alloc,
        ::foundation::core::HeapCount<std::uint8_t, 64>::constant<kModelBytes + kLooseFirstByte>(), std::uint8_t{0});
    constexpr FixedArray<std::size_t, 2> first_bytes{0, kLooseFirstByte};
    for (std::size_t const first_byte : first_bytes) {
        check_door_against_the_text<std::uint32_t>(storage, first_byte);
        check_door_against_the_text<TwoWords>(storage, first_byte);
        check_door_against_the_text<ThreeWords>(storage, first_byte);
    }
}

}  // namespace

int main() {
    test_no_empty_block();
    test_option_of_a_block();
    test_alignments();
    test_zeroed_mint_reads_zero();
    test_try_mints_give_blocks();
    test_fill_reaches_each_byte();
    test_write_in_order();
    test_move();
    test_block_of_a_run_time_alignment();
    test_recounted_block();
    test_layouts_refuse_bad_requests();
    test_windows_lend_disjoint_views();
    test_windows_of_an_option();
    test_nested_windows_find_no_block();
    test_keyed_windows();
    test_windows_refusals();
    test_static_windows_agree_with_the_list();
    test_windows_of_a_view_agree_with_the_text();

    // A writer that leaves a byte with no write, or that gives a byte past the
    // last one, ends the process.  Each refused call runs in a child through
    // expect_dies of the Check family.
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_try_mints_refuse_counts(test);
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            (void)mint_aligned_bytes(::foundation::effects::testing::test().alloc, bytes_of<4, 4>())
                .write(
                    [](::foundation::core::WriteLease<std::uint8_t>& lease) noexcept { lease.put(std::uint8_t{1}); });
        },
        ::foundation::core::TextView{
            "foundation: fatal: the writer of an UnwrittenBytes left 3 of 4 bytes with no write, and gave 0 bytes past "
            "the last one"});
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            (void)mint_aligned_bytes(::foundation::effects::testing::test().alloc, bytes_of<1, 1>())
                .write([](::foundation::core::WriteLease<std::uint8_t>& lease) noexcept {
                    lease.put(std::uint8_t{1});
                    lease.put(std::uint8_t{2});
                });
        },
        ::foundation::core::TextView{
            "foundation: fatal: the writer of an UnwrittenBytes left 0 of 1 bytes with no write, and gave 1 bytes past "
            "the last one"});

    // A count past the storage of a block ends the process.
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            ::foundation::AnyAlignedBytes<64> block{
                mint_aligned_bytes_zeroed(::foundation::effects::testing::test().alloc, bytes_of<100, 64>())};
            static_cast<void>(std::move(block).recounted(ByteCount{129}));
        },
        ::foundation::core::TextView{"a recounted block takes at most the bytes of its storage"});
    return 0;
}
