// The owners of the base on the allocator of the base.
//
// This binary links the arm of src/foundation/os/Heap.cpp that takes each
// block from the allocator of the base (cmake/HeapDoor.cmake).  So each owner
// below takes and releases real slots, real large blocks and real spans.  A block of at
// most 2 MiB is a slot.  A larger one is a large block, up to 1 GiB and for an
// alignment of at most 64 KiB, and else a span.
//
//   - Each owner class takes and releases a block at the sizes around 2 MiB,
//     at each alignment to 2 MiB.  The first byte lies at the alignment, and a
//     zeroed block reads zero.
//   - An owner writes each byte of a large block and gives it back, on its own
//     thread or on another one.  The next zeroed block of the same bytes reads
//     zero in each byte.  So do the next bit set and the next buffer of a hash
//     table.
//   - A plain take of a large block that an owner wrote writes no byte of it.
//   - A block that one thread takes ends on another thread, a slot and a large one.
//   - A child of a fork ends the blocks that its parent took.
//   - After each test, the process holds no live span and no live large block.
//   - A large block of a take that the start of the spaces interrupts is a span, and it leaves no held byte and no
//     span on a stack.  In a process with closed spaces, each such span waits on its stack for the next take.  Threads
//     that take their first large block together leave none on a stack either.
//   - A release that names a wrong count or a wrong address ends the process.
//   - A Box and a Hole of 64 bytes take from the bin of their thread and give
//     back into it, also past the blocks of a bin.  A Box that ends on another
//     thread reaches no bin of that thread.  The door of a constant layout
//     finds each wrong release that the plain door finds.  A build with no
//     AddressSanitizer and no ThreadSanitizer runs these cases on the pop and
//     the push that this unit holds (the path of foundation/core/Storage.h).
//   - A Box in the place of a HeapScope does the same, also past the blocks of a
//     bin and with an object past the largest slot, and a box of an outer scope
//     ends in an inner one.
//   - With no address space for the table of the spans, a door that can fail
//     gives the error span_table_refused, and the plain door ends the process
//     with a text that names the table.
//   - A block of more bytes than the memory and the swap of the host gives the
//     error out_of_memory, and the plain door ends the process.

#include <foundation/AlignedBytes.h>
#include <foundation/Linear.h>
#include <foundation/SwissTableBuffer.h>
#include <foundation/alloc/HeapFront.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/Array.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Grow.h>
#include <foundation/core/Heap.h>
#include <foundation/core/Ref.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Mmap.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>
#include <foundation/heap/LargeTesting.h>
#include <foundation/heap/RawHeap.h>

#include "limited_child.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace fp = ::fixy::process;

using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;
using ::foundation::AlignedBytes;

constexpr std::size_t kUnitBytes = core::kHugePageBytes.raw();
constexpr std::size_t kGiB = std::size_t{1} << 30;
constexpr std::uint8_t kStamp = 0xA5;

[[nodiscard]] core::Alloc alloc_of_test() noexcept { return ::foundation::effects::testing::test().alloc; }

// The blocks of more than 2 MiB that an owner holds: the large blocks of the spaces of
// the process, and the spans of its source, the takes less the gives.  A give onto a
// stack and a give that unmaps are each one give.
[[nodiscard]] std::uint64_t live_spans() noexcept {
    alloc::SpanCounts const counts = alloc::process_span_counts();
    return counts.fresh_maps + counts.stack_takes + counts.huge_takes - counts.stack_gives - counts.unmaps
         + alloc::process_large_blocks.census().blocks;
}

// The first and the last byte of a zeroed run read zero, and the first byte
// lies at the alignment.
template <std::size_t Align>
void check_zeroed(TestRunnerCtx const& test, core::View<std::uint8_t const> bytes) {
    auto const first = bytes.get(0).expect("the first byte");
    CRUCIBLE_TEST_ASSERT(test, *first == 0 && *bytes.get(bytes.size() - 1).expect("the last byte") == 0);
    CRUCIBLE_TEST_ASSERT(test, core::address_of(first).template is_aligned<Align>());
}

// Two owners of zeroed bytes of one size and one alignment, two times.  Each
// one writes its first and its last byte, so the second round takes blocks
// that the first round wrote.
template <std::size_t Bytes, std::size_t Align>
void take_zeroed_owners(TestRunnerCtx const& test) {
    std::uint64_t const before = live_spans();
    for (int round = 0; round < 2; ++round) {
        AlignedBytes<Align> block = ::foundation::mint_aligned_bytes_zeroed(
            alloc_of_test(), alloc::BlockBytes<Align>::template constant<Bytes>());
        CRUCIBLE_TEST_ASSERT(test, block.size() == Bytes);
        check_zeroed<Align>(test, std::as_const(block).view());
        *block.view().get(0).expect("the first byte") = kStamp;
        *block.view().get(Bytes - 1).expect("the last byte") = kStamp;
        core::HeapArray<std::uint8_t, core::Alloc, Align> array = core::mint_heap_array_zeroed<std::uint8_t, Align>(
            alloc_of_test(), core::HeapCount<std::uint8_t, Align>::template constant<Bytes>());
        check_zeroed<Align>(test, array.view());
        array.set(0, kStamp);
        array.set(Bytes - 1, kStamp);
        // Each owner takes its bytes rounded up to the alignment and no more.  So an owner of 2 MiB is a slot, and an
        // owner of more is a large block or a span.
        CRUCIBLE_TEST_ASSERT(test, live_spans() == before + (Bytes > kUnitBytes ? 2U : 0U));
    }
    CRUCIBLE_TEST_ASSERT(test, live_spans() == before);
}

template <std::size_t Align>
void take_each_size(TestRunnerCtx const& test) {
    take_zeroed_owners<kUnitBytes - 16, Align>(test);
    take_zeroed_owners<kUnitBytes, Align>(test);
    take_zeroed_owners<kUnitBytes + 1, Align>(test);
}

// A block of one byte more than 1 GiB, two times.  Each mint of a HeapArray
// writes each element, and a block that comes from a stack of the source takes
// a fill of its bytes, so a test with such an owner would hold 1 GiB of memory.
// The stacks hold spans to 1 GiB, so this block is a mapping of its own, and
// each round maps it fresh.  The test then touches two pages.
void take_the_largest_block(TestRunnerCtx const& test) {
    constexpr std::size_t kPastTheStacks = kGiB + 1;
    std::uint64_t const before = live_spans();
    std::uint64_t const unmaps = alloc::process_span_counts().unmaps;
    for (int round = 0; round < 2; ++round) {
        AlignedBytes<64> block =
            ::foundation::mint_aligned_bytes_zeroed(alloc_of_test(), alloc::BlockBytes<64>::constant<kPastTheStacks>());
        check_zeroed<64>(test, std::as_const(block).view());
        *block.view().get(0).expect("the first byte") = kStamp;
        *block.view().get(kPastTheStacks - 1).expect("the last byte") = kStamp;
        CRUCIBLE_TEST_ASSERT(test, live_spans() == before + 1);
    }
    CRUCIBLE_TEST_ASSERT(test, live_spans() == before && alloc::process_span_counts().unmaps == unmaps + 2);
}

void owners_around_the_largest_slot(TestRunnerCtx const& test) {
    take_each_size<1>(test);
    take_each_size<16>(test);
    take_each_size<64>(test);
    take_each_size<4096>(test);
    take_each_size<std::size_t{64} << 10>(test);
    take_each_size<kUnitBytes>(test);
    take_the_largest_block(test);
    pass(test, "  owners_around_the_largest_slot: PASSED\n");
}

// An object of more than 2 MiB, for a Box.
struct WideObject final {
    core::FixedArray<std::uint8_t, 3 * kUnitBytes / 2> bytes{};
};

// The other owners of the heap door past 2 MiB: a Box, a FixedHeapArray, a
// MaskedArray, and a GrowText whose growth passes each class and then takes
// spans.
void other_owners_past_the_largest_slot(TestRunnerCtx const& test) {
    std::uint64_t const before = live_spans();
    {
        core::Box<WideObject> object = core::mint_box<WideObject>(alloc_of_test());
        object->bytes.set(core::index<0>(), kStamp);
        auto const fixed =
            core::mint_fixed_heap_array<std::uint8_t, kUnitBytes + 64, 64>(alloc_of_test(), std::uint8_t{7});
        CRUCIBLE_TEST_ASSERT(test, *fixed.view().get(kUnitBytes + 63).expect("the last byte") == 7);
        core::MaskedArray<std::uint64_t> const masked = core::mint_masked_array<std::uint64_t>(
            alloc_of_test(), core::MaskedCount::check(kUnitBytes / 4).expect("a power of two"));
        CRUCIBLE_TEST_ASSERT(test, masked.at_masked(kUnitBytes / 4 - 1) == 0);
        CRUCIBLE_TEST_ASSERT(test, live_spans() == before + 3);
        core::GrowText text = core::mint_grow_text(2 * kUnitBytes);
        while (text.size() < kUnitBytes + 4096) {
            CRUCIBLE_TEST_ASSERT(
                test,
                text.try_append(alloc_of_test(), core::TextView{"a line of a text that grows past 2 MiB\n"}).is_ok());
        }
        CRUCIBLE_TEST_ASSERT(test, live_spans() == before + 4);
    }
    CRUCIBLE_TEST_ASSERT(test, live_spans() == before);
    pass(test, "  other_owners_past_the_largest_slot: PASSED\n");
}

// The count of the bytes of the block that are not zero.  Complexity: linear
// in the bytes.
[[nodiscard]] std::size_t bytes_not_zero(AlignedBytes<64> const& block) noexcept {
    std::size_t found = 0;
    for (std::uint8_t const byte : block.view()) {
        found += std::size_t{byte != 0};
    }
    return found;
}

// A block of Bytes bytes whose each byte holds the stamp.
template <std::size_t Bytes>
[[nodiscard]] AlignedBytes<64> written_block() noexcept {
    return ::foundation::mint_aligned_bytes(alloc_of_test(), alloc::BlockBytes<64>::constant<Bytes>()).fill(kStamp);
}

// The memory that the process holds.  A take of a block that an owner wrote before leaves
// the count as it is, and a take of fresh memory raises it.
[[nodiscard]] std::size_t held_bytes() noexcept { return alloc::process_held_memory.held().raw(); }

// A zeroed block of Bytes bytes comes from a block that an owner wrote, and
// each of its bytes reads zero.
template <std::size_t Bytes>
void take_zeroed_from_a_written_span(TestRunnerCtx const& test) {
    std::size_t const held = held_bytes();
    AlignedBytes<64> const block =
        ::foundation::mint_aligned_bytes_zeroed(alloc_of_test(), alloc::BlockBytes<64>::constant<Bytes>());
    CRUCIBLE_TEST_ASSERT(test, held_bytes() == held);
    CRUCIBLE_TEST_ASSERT(test, block.size() == Bytes && bytes_not_zero(block) == 0);
}

// The bytes that the owners below take, and the words of them.
constexpr std::size_t kSpanBytes = 3 * kUnitBytes;
constexpr std::size_t kSpanWords = kSpanBytes / sizeof(std::uint64_t);

// A plain take of a block that an owner wrote writes no byte: each word of the block
// still holds the stamp.  A block that nobody wrote gives no read, so the test keeps the
// address of the owner before.  A take gets the lowest place that holds it, so the block
// has that address.
void plain_door_writes_no_byte(TestRunnerCtx const& test) {
    constexpr std::uint64_t kStampWord = 0x0101010101010101ULL * kStamp;
    alloc::AddressWord const lowest = alloc::process_large_blocks.take(core::ByteCount{kSpanBytes});
    std::uint64_t const start = static_cast<std::uint64_t>(lowest);
    CRUCIBLE_TEST_ASSERT(test, alloc::process_large_blocks.try_give(lowest, core::ByteCount{kSpanBytes}));
    static_cast<void>(written_block<kSpanBytes>());
    std::size_t const held = held_bytes();
    auto const block = ::foundation::mint_aligned_bytes(alloc_of_test(), alloc::BlockBytes<64>::constant<kSpanBytes>());
    CRUCIBLE_TEST_ASSERT(test, held_bytes() == held && block.size() == kSpanBytes);
    std::size_t kept = 0;
    for (std::size_t word = 0; word < kSpanWords; ++word) {
        alloc::AddressWord const place{start + word * sizeof(std::uint64_t)};
        kept += std::size_t{::foundation::heap::RawHeap::read_first_word(test.cap(), place) == kStampWord};
    }
    CRUCIBLE_TEST_ASSERT(test, kept == kSpanWords);
}

// The tag of the bit set of the test.
struct SetTag final {};

// The other owners that promise zeros, each one on a span that an owner wrote: the
// empty set of a bit set, and a hash table buffer whose control bytes are empty and
// whose slots are null.  Each take gets the granules of the written block.
void owners_of_zeros_on_a_written_span(TestRunnerCtx const& test) {
    using Count = core::Quantity<core::unit::Element, std::uint32_t>;
    static_cast<void>(written_block<kSpanBytes>());
    {
        std::size_t const held = held_bytes();
        auto const set = core::mint_heap_bit_set<SetTag>(alloc_of_test(), Count{std::uint32_t{kSpanBytes * 8}});
        CRUCIBLE_TEST_ASSERT(test, held_bytes() == held && set.is_empty());
    }
    static_cast<void>(written_block<kSpanBytes>());
    {
        using Buffer = ::foundation::SwissTableBuffer<std::uint64_t>;
        constexpr std::size_t kCapacity = std::size_t{1} << 19;
        std::size_t const held = held_bytes();
        Buffer const buffer = Buffer::allocate(alloc_of_test(), kCapacity);
        CRUCIBLE_TEST_ASSERT(test, held_bytes() == held && buffer.alloc_bytes() > 2 * kUnitBytes);
        std::uint64_t seen = 0;
        for (std::uint64_t const slot : buffer.slots())
            seen |= slot;
        std::size_t empty = 0;
        for (std::int8_t const control : buffer.ctrl())
            empty += std::size_t{control == ::foundation::swiss_table_empty_control};
        CRUCIBLE_TEST_ASSERT(test, seen == 0 && empty == kCapacity);
    }
}

// A zeroed large block clears the granules that had an owner before, and no other
// byte.  An owner writes each byte of such a block and gives it back.  The next
// zeroed block of the same granules reads zero in each byte.
//   - The same thread gives the block back, and another thread does.
//   - A smaller zeroed block of the same granules comes between, so the bytes past
//     it keep the stamp.  The next block of all these granules reads zero there.
//   - A slot of 2 MiB, which the door fills itself.
// The large blocks of each NUMA node lie apart, and a take asks the node of its
// thread.  So the calling thread stays on one node.
void reuse_written_blocks(TestRunnerCtx const& test) {
    constexpr std::size_t whole = 3 * kUnitBytes;
    constexpr std::size_t part = 2 * kUnitBytes + 4096;
    static_cast<void>(written_block<whole>());
    take_zeroed_from_a_written_span<whole>(test);

    static_cast<void>(written_block<whole>());
    take_zeroed_from_a_written_span<part>(test);
    take_zeroed_from_a_written_span<whole>(test);

    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{},
                                                   [block = written_block<whole>()]() mutable noexcept {
                                                       std::size_t const written = bytes_not_zero(block);
                                                       AlignedBytes<64> const ended = std::move(block);
                                                       return written;
                                                   })
                            .expect("the host starts the thread of the test");
    CRUCIBLE_TEST_ASSERT(test, values.at(::fixy::index<0>()) == whole);
    take_zeroed_from_a_written_span<whole>(test);

    std::uint64_t const spans = live_spans();
    static_cast<void>(written_block<kUnitBytes>());
    AlignedBytes<64> const slot =
        ::foundation::mint_aligned_bytes_zeroed(alloc_of_test(), alloc::BlockBytes<64>::constant<kUnitBytes>());
    CRUCIBLE_TEST_ASSERT(test, bytes_not_zero(slot) == 0 && live_spans() == spans);
}

// Runs the cases above on a thread that stays on the CPU where this thread runs
// at the call, so the kernel moves it to no other node.
void written_blocks_come_back_zeroed(TestRunnerCtx const& test) {
    ::foundation::algebra::lattices::AffinityMask const one_cpu =
        ::foundation::algebra::lattices::mask_of_cpu(
            ::fixy::sched::read_current_cpu(test).expect("the kernel gives the CPU of this thread"))
            .expect("the CPU of this thread has a mask");
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{.affinity = one_cpu}, []() noexcept {
            TestRunnerCtx const own{::foundation::effects::testing::test()};
            plain_door_writes_no_byte(own);
            owners_of_zeros_on_a_written_span(own);
            reuse_written_blocks(own);
            return true;
        }).expect("the host starts the thread of the test");
    CRUCIBLE_TEST_ASSERT(test, values.at(::fixy::index<0>()));
    pass(test, "  written_blocks_come_back_zeroed: PASSED\n");
}

using Bytes = core::HeapArray<std::uint8_t, core::Alloc, 64>;

[[nodiscard]] Bytes zeroed_bytes(std::size_t count) noexcept {
    return core::mint_heap_array_zeroed<std::uint8_t, 64>(
        alloc_of_test(), core::HeapCount<std::uint8_t, 64>::check(count).expect("a count of the test"));
}

// This thread takes a slot and a large block, and another thread ends them.  That
// thread takes a slot and a large block too, and this thread ends them.
void blocks_end_on_another_thread(TestRunnerCtx const& test) {
    std::uint64_t const before = live_spans();
    Bytes slot = zeroed_bytes(kUnitBytes);
    Bytes large = zeroed_bytes(kUnitBytes + 1);
    CRUCIBLE_TEST_ASSERT(test, live_spans() == before + 1);
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto values =
        ::fixy::thread::run_joined(
            bg, ::fixy::thread::ThreadOptions{},
            [slot = std::move(slot), large = std::move(large)]() mutable noexcept {
                std::size_t const count = slot.size() + large.size();
                slot = zeroed_bytes(1);
                large = zeroed_bytes(1);
                return count;
            },
            []() noexcept { return zeroed_bytes(kUnitBytes); }, []() noexcept { return zeroed_bytes(3 * kUnitBytes); })
            .expect("the host starts the threads of the test");
    CRUCIBLE_TEST_ASSERT(test, values.at(::fixy::index<0>()) == 2 * kUnitBytes + 1);
    CRUCIBLE_TEST_ASSERT(test, live_spans() == before + 1);
    {
        auto const ended = std::move(values);
        CRUCIBLE_TEST_ASSERT(test, ended.at(::fixy::index<2>()).size() == 3 * kUnitBytes);
    }
    CRUCIBLE_TEST_ASSERT(test, live_spans() == before);
    pass(test, "  blocks_end_on_another_thread: PASSED\n");
}

// A child of a fork ends its own copies of the large block and of the slot that the
// parent took, and it takes and ends one more large block.  The parent keeps its own.
void child_ends_the_blocks_of_its_parent(TestRunnerCtx const& test) {
    Bytes slot = zeroed_bytes(kUnitBytes);
    Bytes large = zeroed_bytes(2 * kUnitBytes);
    std::uint64_t const held = live_spans();
    fp::Child child = fp::spawn_child(test, [&test, &slot, &large, held] noexcept {
                          slot = zeroed_bytes(1);
                          large = zeroed_bytes(1);
                          CRUCIBLE_TEST_ASSERT(test, live_spans() == held - 1);
                          Bytes const again = zeroed_bytes(2 * kUnitBytes);
                          CRUCIBLE_TEST_ASSERT(test, live_spans() == held && again.size() == 2 * kUnitBytes);
                      }).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    ::crucible::test::require_clean_exit(test, report);
    CRUCIBLE_TEST_ASSERT(test, live_spans() == held && slot.size() == kUnitBytes && large.size() == 2 * kUnitBytes);
    pass(test, "  child_ends_the_blocks_of_its_parent: PASSED\n");
}

// The offset, through a body that the compiler does not see.  With a constant
// offset above zero in sight, GCC refuses the release below at compile time,
// because the heap door names the release of its storage.
[[nodiscard, gnu::noipa]] std::size_t hidden(std::size_t offset) noexcept { return offset; }

// Takes a block of the bytes at the alignment 64, and gives the address at the offset of
// its first byte back with the count of given bytes.  The give takes the state of an
// owner, so the state of an AlignedBytes at the alignment 1 names the address and the
// count.
void take_and_give(std::size_t bytes, std::size_t offset, std::size_t given) noexcept {
    using Facts = core::detail::BoundedCount<std::uint8_t, 64>;
    using State = core::detail::owner::AlignedBytesState<1, core::Alloc>;
    std::uint8_t& first = *core::detail::take_storage_<Facts>(
        alloc_of_test(), Facts::count::check(bytes).expect("the count of the test is a layout"));
    core::detail::OwnerBlocks::give_blocks(State{&first + hidden(offset), given});
}

// A release whose bytes or whose address is wrong ends the process: a slot
// with the count of a large block, a large block with the count of a slot, a large
// block with more bytes than it holds, and an address inside a large block.
void wrong_releases_end_the_process(TestRunnerCtx const& test) {
    constexpr std::size_t slot = 4096;
    constexpr std::size_t large = 2 * kUnitBytes;
    take_and_give(slot, 0, slot);
    take_and_give(large, 0, large);
    expect_dies(
        test, [] noexcept { take_and_give(slot, 0, 2 * kUnitBytes); }, core::TextView{"and no block starts there"});
    expect_dies(test, [] noexcept { take_and_give(large, 0, 4096); }, core::TextView{"outside the window of the heap"});
    expect_dies(
        test, [] noexcept { take_and_give(large, 0, 3 * kUnitBytes); },
        core::TextView{"so the count of the release is wrong"});
    expect_dies(
        test, [] noexcept { take_and_give(large, kUnitBytes, 2 * kUnitBytes); },
        core::TextView{"and no block starts there"});
    pass(test, "  wrong_releases_end_the_process: PASSED\n");
}

// An object of 64 bytes, for a Box whose layout names a slot.
struct SmallObject final {
    core::FixedArray<std::uint64_t, 8> words{};
};

constexpr alloc::SizeClass kSmallClass =
    alloc::class_for(alloc::Layout::of<SmallObject>()).expect("64 bytes have a size class");

// The blocks in the bin of the class of a SmallObject on this thread.
[[nodiscard]] std::size_t small_blocks_in_bin() noexcept {
    return alloc::current_front().bin_blocks(kSmallClass).raw();
}

// A mint of a Box and of a Hole takes one block of the bin of this thread, and
// the end of each one gives it back.  A Box in a Hole takes none.
void constant_layouts_use_the_bin(TestRunnerCtx const& test) {
    core::Box<SmallObject> const first = core::mint_box<SmallObject>(alloc_of_test());
    std::size_t const full = small_blocks_in_bin();
    CRUCIBLE_TEST_ASSERT(test, full != 0);
    {
        core::Box<SmallObject> const second = core::mint_box<SmallObject>(alloc_of_test());
        CRUCIBLE_TEST_ASSERT(test, small_blocks_in_bin() == full - 1);
    }
    CRUCIBLE_TEST_ASSERT(test, small_blocks_in_bin() == full);
    {
        auto hole = core::mint_hole<sizeof(SmallObject), alignof(SmallObject)>(alloc_of_test());
        CRUCIBLE_TEST_ASSERT(test, small_blocks_in_bin() == full - 1);
        core::Box<SmallObject> const in_hole = core::mint_box<SmallObject>(std::move(hole));
        CRUCIBLE_TEST_ASSERT(test, small_blocks_in_bin() == full - 1);
    }
    CRUCIBLE_TEST_ASSERT(test, small_blocks_in_bin() == full);
    pass(test, "  constant_layouts_use_the_bin: PASSED\n");
}

// More live Boxes than a bin holds, so the mints empty the bin and the ends fill
// it.  Each Box keeps its own number, so no two hold one block.  Two rounds, so
// the second one takes the blocks that the first one gave back.
void boxes_past_a_bin(TestRunnerCtx const& test) {
    constexpr std::size_t kBoxes = 3 * std::size_t{alloc::bin_capacity(kSmallClass)};
    for (int round = 0; round < 2; ++round) {
        core::FixedArray<core::Option<core::Box<SmallObject>>, kBoxes> boxes{};
        for (core::Index<kBoxes> const row : core::IndexRange<kBoxes>{}) {
            core::Box<SmallObject> box = core::mint_box<SmallObject>(alloc_of_test());
            box->words.set(core::index<7>(), row.raw());
            boxes.set(row, core::some(std::move(box)));
        }
        for (core::Index<kBoxes> const row : core::IndexRange<kBoxes>{}) {
            core::Box<SmallObject> const box =
                boxes.exchange(row, core::none).expect("the loop above put a Box at each row");
            CRUCIBLE_TEST_ASSERT(test, box->words.at(core::index<7>()) == row.raw());
        }
        CRUCIBLE_TEST_ASSERT(test, small_blocks_in_bin() <= alloc::bin_capacity(kSmallClass));
    }
    pass(test, "  boxes_past_a_bin: PASSED\n");
}

// A Box that ends on another thread goes to the heap of its block and into no
// bin of this thread.
void box_ends_on_another_thread(TestRunnerCtx const& test) {
    core::Box<SmallObject> moved = core::mint_box<SmallObject>(alloc_of_test());
    moved->words.set(core::index<0>(), 41);
    std::size_t const held = small_blocks_in_bin();
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [box = std::move(moved)]() mutable noexcept {
            core::Box<SmallObject> const own = core::mint_box<SmallObject>(alloc_of_test());
            std::size_t const before = small_blocks_in_bin();
            std::uint64_t const word = box->words.at(core::index<0>());
            { core::Box<SmallObject> const ended = std::move(box); }
            return word + (small_blocks_in_bin() == before ? 1U : 0U);
        }).expect("the host starts the thread of the test");
    CRUCIBLE_TEST_ASSERT(test, values.at(::fixy::index<0>()) == 42 && small_blocks_in_bin() == held);
    pass(test, "  box_ends_on_another_thread: PASSED\n");
}

// An object past the largest slot, which each place takes from the raw door.
struct LargeObject {
    core::FixedArray<std::uint8_t, kUnitBytes + 1> bytes;
};

// A Box in the place of a scope takes one block of the bin of this thread, and its
// end gives it back.  A move takes none, a Hole keeps the block of its Box, and a
// box of an outer scope ends in an inner one.
void local_boxes_use_the_bin(TestRunnerCtx const& test) {
    core::Box<SmallObject> const first = core::mint_box<SmallObject>(alloc_of_test());
    std::size_t const full = small_blocks_in_bin();
    CRUCIBLE_TEST_ASSERT(test, full != 0);
    bool const is_sound = ::foundation::heap::mint_heap_scope(alloc_of_test(), [full](auto& scope) noexcept {
        auto box = core::mint_box<SmallObject>(scope.place());
        box->words.set(core::index<7>(), 41);
        auto moved = std::move(box);
        bool const takes_one = small_blocks_in_bin() == full - 1 && moved->words.at(core::index<7>()) == 41;
        auto hole = core::mint_hole(std::move(moved));
        auto again = core::mint_box<SmallObject>(std::move(hole));
        again->words.set(core::index<7>(), 42);
        bool const keeps_one = small_blocks_in_bin() == full - 1;
        std::uint64_t const word = ::foundation::heap::mint_heap_scope(alloc_of_test(), [&again](auto& inner) noexcept {
            auto const own = core::mint_box<SmallObject>(inner.place());
            auto const ended = std::move(again);
            return own->words.at(core::index<7>()) + ended->words.at(core::index<7>());
        });
        return takes_one && keeps_one && word == 42 && small_blocks_in_bin() == full;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound && small_blocks_in_bin() == full);
    pass(test, "  local_boxes_use_the_bin: PASSED\n");
}

// More boxes of a scope at one time than a bin holds: the takes refill the bin, the
// ends flush it, and each box keeps its own word.  An object past the largest slot
// is a large block, which goes back at the end of its box.
void local_boxes_past_a_bin(TestRunnerCtx const& test) {
    std::uint64_t const spans = live_spans();
    bool const is_sound = ::foundation::heap::mint_heap_scope(alloc_of_test(), [spans](auto& scope) noexcept {
        using Local =
            ::foundation::heap::LocalBox<SmallObject, typename std::remove_cvref_t<decltype(scope)>::brand_type>;
        constexpr std::size_t kLocalBoxes = 2 * std::size_t{alloc::bin_capacity(kSmallClass)};
        core::FixedList<Local, kLocalBoxes> boxes{};
        while (boxes.size() < kLocalBoxes) {
            Local box = core::mint_box<SmallObject>(scope.place());
            box->words.set(core::index<7>(), boxes.size());
            static_cast<void>(boxes.append(std::move(box)).expect("the loop tests for room"));
        }
        std::size_t found = 0;
        for (Local const& box : boxes.view()) {
            found += box->words.at(core::index<7>()) == found ? 1U : 0U;
        }
        auto const large = core::mint_box<LargeObject>(scope.place());
        return found == boxes.size() && live_spans() == spans + 1 && large->bytes.at(core::index<kUnitBytes>()) == 0;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound && live_spans() == spans);
    CRUCIBLE_TEST_ASSERT(test, small_blocks_in_bin() <= alloc::bin_capacity(kSmallClass));
    pass(test, "  local_boxes_past_a_bin: PASSED\n");
}

// Gives the address at the offset of a taken block back through the door of a
// constant layout, more times than a bin holds, so the bin gives its blocks to
// their slabs.  The door takes the state of an owner, so the state of a Hole names
// the address.  The function hides the address, because GCC knows the release door
// of the storage and refuses a second release that it sees.
using SmallHole = core::detail::owner::HoleState<sizeof(SmallObject), alignof(SmallObject), core::Alloc>;

void give_many_times(std::size_t offset) noexcept {
    std::uint8_t& first = *static_cast<std::uint8_t*>(core::detail::take_storage_<SmallHole::facts>(alloc_of_test()));
    for (std::size_t time = 0; time < 2 * std::size_t{alloc::bin_capacity(kSmallClass)}; ++time) {
        core::detail::OwnerBlocks::give_blocks(SmallHole{&first + hidden(offset)});
    }
}

// The door of a constant layout finds each wrong release that the plain door
// finds: a second release, an address inside a slot, and an address outside
// the window of the heap.
void wrong_constant_releases_end_the_process(TestRunnerCtx const& test) {
    expect_dies(test, [] noexcept { give_many_times(0); }, core::TextView{"a second release of the block at"});
    expect_dies(
        test, [] noexcept { give_many_times(8); }, core::TextView{"which is not the first byte of a slot of its slab"});
    expect_dies(
        test,
        [] noexcept {
            using Span = core::detail::UntypedBytes<2 * kUnitBytes, 64>;
            core::detail::OwnerBlocks::give_blocks(
                SmallHole{static_cast<std::uint8_t*>(core::detail::take_storage_<Span>(alloc_of_test())) + hidden(0)});
        },
        core::TextView{"outside the window of the heap"});
    pass(test, "  wrong_constant_releases_end_the_process: PASSED\n");
}

// The address space that a child can still take: room for a span of 16 MiB,
// and none for the table of the spans.
constexpr core::ByteCount kRoomOfOneSpan{std::size_t{64} << 20};
constexpr std::size_t kSpanOfTheLimit = std::size_t{16} << 20;

// In a process with a ready heap and with no address space for the table, the
// doors that can fail give their error, and a slot still comes.  The plain
// door ends the process, and its text names the table.  The test runs before
// each other span of this process, so no table exists yet.
void refused_table_reaches_each_door(TestRunnerCtx const& test) {
    Bytes const ready = zeroed_bytes(64);
    CRUCIBLE_TEST_ASSERT(test, ready.size() == 64 && live_spans() == 0);
    using LineBytes = alloc::BlockBytes<64>;
    fp::ChildReport const failing = ::crucible::test::run_under_limit_as_is(test, kRoomOfOneSpan, [&test] noexcept {
        LineBytes const bytes = LineBytes::constant<kSpanOfTheLimit>();
        auto const names_the_table = [](alloc::AllocError error) noexcept {
            return error == alloc::AllocError::span_table_refused;
        };
        CRUCIBLE_TEST_ASSERT(test,
                             ::foundation::try_mint_aligned_bytes(alloc_of_test(), bytes).is_err_and(names_the_table));
        CRUCIBLE_TEST_ASSERT(
            test, ::foundation::try_mint_aligned_bytes_zeroed(alloc_of_test(), bytes).is_err_and(names_the_table));
        CRUCIBLE_TEST_ASSERT(test, zeroed_bytes(4096).size() == 4096 && live_spans() == 0);
    });
    ::crucible::test::require_clean_exit(test, failing);
    fp::ChildReport const ending = ::crucible::test::run_under_limit_as_is(
        test, kRoomOfOneSpan, [] noexcept { static_cast<void>(zeroed_bytes(kSpanOfTheLimit)); });
    ::crucible::test::require_death(test, ending, core::TextView{"the kernel gave no address space for the table of "});
    pass(test, "  refused_table_reaches_each_door: PASSED\n");
}

// The owner of the map of a question to the kernel.
struct QuestionMap final {
    using permission_row = ::foundation::effects::Row<>;
};

using MapCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Test,
    ::foundation::effects::Row<::foundation::effects::Effect::Test, ::foundation::effects::Effect::Alloc,
                               ::foundation::effects::Effect::IO, ::foundation::effects::Effect::Block>>;

// The first count of bytes, from 4 GiB on in powers of two, that the kernel
// does not map as memory of one private map, or none up to half of the largest
// block.  The map has the form of a large block of the C library, so the kernel
// counts its bytes against the memory and the swap of the host.  The answer of
// the kernel is the reference of the case, and no file of the host is: a
// container can show its own memory in such a file, and the kernel still
// counts against the host.  No map touches a page.
[[nodiscard]] core::Option<core::ByteCount> first_bytes_past_the_host() {
    namespace mm = ::fixy::mmap;
    MapCtx const ctx{::foundation::effects::testing::test()};
    auto owner = ::foundation::permissions::mint_permission_root<QuestionMap>();
    core::Option<core::ByteCount> refused = core::none;
    for (std::size_t bytes = 4 * kGiB; refused.is_none() && bytes < alloc::kMaxBlockBytes; bytes *= 2) {
        bool const is_mapped =
            mm::mint_mmap_anon<::fixy::atom::mmap::with_prot<mm::prot::WriteCopy>,
                               ::fixy::atom::mmap::with_share<mm::share::Anonymous>>(ctx, owner, core::ByteCount{bytes})
                .match(
                    [](auto region) noexcept {
                        [[maybe_unused]] auto const ended = std::move(region).consume();
                        return true;
                    },
                    [](::foundation::os::Errno /*refusal*/) noexcept { return false; });
        if (!is_mapped) refused = core::some(core::ByteCount{bytes});
    }
    ::foundation::linear::drop(std::move(owner));
    return refused;
}

// A block of the bytes, which the kernel does not map, gives out_of_memory at
// the doors that can fail, and the plain door ends the process with the reason.
// The refusal comes at the take, because no page of a granted block could tell
// it later.
void refuse_block_of(TestRunnerCtx const& test, core::ByteCount count) {
    using LineBytes = alloc::BlockBytes<64>;
    LineBytes const bytes = LineBytes::check(count.raw()).expect("a size of the loop fits a block");
    auto const is_no_memory = [](alloc::AllocError error) noexcept {
        return error == alloc::AllocError::out_of_memory;
    };
    std::uint64_t const before = live_spans();
    CRUCIBLE_TEST_ASSERT(test, ::foundation::try_mint_aligned_bytes(alloc_of_test(), bytes).is_err_and(is_no_memory));
    CRUCIBLE_TEST_ASSERT(test,
                         ::foundation::try_mint_aligned_bytes_zeroed(alloc_of_test(), bytes).is_err_and(is_no_memory));
    CRUCIBLE_TEST_ASSERT(test, live_spans() == before && zeroed_bytes(3 * kUnitBytes).size() == 3 * kUnitBytes);
    expect_dies(
        test, [bytes] noexcept { static_cast<void>(::foundation::mint_aligned_bytes(alloc_of_test(), bytes)); },
        core::TextView{"the host gave no memory for a block of more than 2 MiB"});
    pass(test, "  block_past_the_host_is_refused: PASSED ({} GiB)\n", bytes.raw() / kGiB);
}

void block_past_the_host_is_refused(TestRunnerCtx const& test) {
    first_bytes_past_the_host().match(
        [&test](core::ByteCount count) { refuse_block_of(test, count); },
        [] {
            core::report(core::Sink::Err,
                         "block_past_the_host_is_refused: SKIPPED (the kernel maps each size up to {} GiB, as with "
                         "vm.overcommit_memory=1 or on a host with more memory)\n",
                         alloc::kMaxBlockBytes / 2 / kGiB);
        });
}

// Runs the body in a child, whose spaces no take opened.
template <class Body>
void run_in_child(TestRunnerCtx const& test, Body const& body) {
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    ::crucible::test::require_clean_exit(test, report);
}

// A take that meets the start of another thread waits for its end.  Here that start goes back in place of an end, so the
// waiting take makes the reservation and gets a large block.  On a busy host, the other thread can lose its CPU for longer
// than the wait.  So the case asks some processes, one after the other, until one has the block.
void take_waits_for_the_start_of_another_thread(TestRunnerCtx const& test) {
    constexpr int kProcesses = 5;
    constexpr int kPausesOfStart = 3000;
    constexpr std::uint8_t kGotBlock = 3;
    constexpr std::uint8_t kGotSpan = 4;
    bool has_block = false;
    for (int process = 0; process < kProcesses && !has_block; ++process) {
        auto const body = [&test] noexcept {
            CRUCIBLE_TEST_ASSERT(test, ::foundation::heap::LargeTesting::leave_range_start(test.cap()));
            core::Atomic<std::uint32_t> is_asked{0};
            core::Atomic<std::uint64_t> taken{0};
            auto taker = [&is_asked, &taken]() noexcept {
                TestRunnerCtx const own{::foundation::effects::testing::test()};
                // The start of the allocator itself takes longer than the pauses, so a small block comes first.
                static_cast<void>(zeroed_bytes(1));
                is_asked.store_release(1);
                alloc::AddressWord const block =
                    ::foundation::heap::RawHeap::take_of_address(own.cap(), core::ByteCount{kSpanBytes});
                taken.store_release(static_cast<std::uint64_t>(block));
            };
            auto starter = [&is_asked]() noexcept {
                while (is_asked.load_acquire() == 0)
                    CRUCIBLE_SPIN_PAUSE;
                for (int pause = 0; pause < kPausesOfStart; ++pause)
                    CRUCIBLE_SPIN_PAUSE;
                TestRunnerCtx const own{::foundation::effects::testing::test()};
                CRUCIBLE_TEST_ASSERT(own, ::foundation::heap::LargeTesting::take_back_range_start(own.cap()));
            };
            ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
            ::fixy::thread::run_joined_raw_probe(bg, test, "one thread ends the start that the other one waits for",
                                                 ::fixy::thread::ThreadOptions{}, std::move(taker), std::move(starter))
                .expect("the host starts the threads of the case");
            fp::exit_now(test, taken.load_acquire() % alloc::kGranuleBytes == 0 ? kGotBlock : kGotSpan);
        };
        fp::ChildReport const report = fp::wait(fp::spawn_child(test, body).expect("the test starts a child"))
                                           .expect("the test waits for its child");
        CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(kGotBlock) || report.is_exit_with(kGotSpan));
        has_block = report.is_exit_with(kGotBlock);
    }
    CRUCIBLE_TEST_ASSERT(test, has_block);
    pass(test, "  take_waits_for_the_start_of_another_thread: PASSED\n");
}

// Four threads that take their first large block together, in some processes.  One of them makes the reservation.  Each other
// thread waits for it, or it gets a span after a long wait.  In both cases, no stack keeps the pages of a block.
void threads_start_with_large_blocks(TestRunnerCtx const& test) {
    using ::foundation::heap::RawHeap;
    constexpr int kProcesses = 12;
    constexpr std::uint32_t kThreads = 4;
    for (int process = 0; process < kProcesses; ++process) {
        run_in_child(test, [&test] noexcept {
            core::Atomic<std::uint32_t> arrived{0};
            auto const body_of_thread = [&arrived]() noexcept {
                return [&arrived]() noexcept {
                    TestRunnerCtx const own{::foundation::effects::testing::test()};
                    static_cast<void>(arrived.fetch_add_acq_rel(1));
                    while (arrived.load_acquire() != kThreads)
                        CRUCIBLE_SPIN_PAUSE;
                    alloc::AddressWord const block = RawHeap::take_of_address(own.cap(), core::ByteCount{kSpanBytes});
                    RawHeap::write_first_word(own.cap(), block, static_cast<std::uint64_t>(block));
                    CRUCIBLE_TEST_ASSERT(own, RawHeap::read_first_word(own.cap(), block)
                                                  == static_cast<std::uint64_t>(block));
                    RawHeap::release_address(own.cap(), block);
                };
            };
            ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
            ::fixy::thread::run_joined_raw_probe(bg, test, "four threads count their arrival in one cell on purpose",
                                                 ::fixy::thread::ThreadOptions{}, body_of_thread(), body_of_thread(),
                                                 body_of_thread(), body_of_thread())
                .expect("the host starts the threads of the case");
            alloc::SpanCounts const counts = alloc::process_span_counts();
            CRUCIBLE_TEST_ASSERT(test, counts.stack_gives == 0 && counts.fresh_maps == counts.unmaps);
            CRUCIBLE_TEST_ASSERT(test, alloc::process_large_blocks.is_open() && live_spans() == 0);
        });
    }
    pass(test, "  threads_start_with_large_blocks: PASSED\n");
}

// Takes a block of 6 MiB from each of the three heap doors, writes it and gives it back.  The last door writes its mark in
// front of a span, so the address of the block tells if the block is a span.
void use_each_large_door(TestRunnerCtx const& test, std::size_t rest_of_address) noexcept {
    using ::foundation::heap::RawHeap;
    static_cast<void>(written_block<kSpanBytes>());
    {
        AlignedBytes<64> const zeroed =
            ::foundation::mint_aligned_bytes_zeroed(alloc_of_test(), alloc::BlockBytes<64>::constant<kSpanBytes>());
        CRUCIBLE_TEST_ASSERT(test, bytes_not_zero(zeroed) == 0);
    }
    alloc::AddressWord const block = RawHeap::take_of_address(test.cap(), core::ByteCount{kSpanBytes});
    CRUCIBLE_TEST_ASSERT(test, static_cast<std::uint64_t>(block) % alloc::kGranuleBytes == rest_of_address);
    RawHeap::write_first_word(test.cap(), block, 7);
    CRUCIBLE_TEST_ASSERT(test, RawHeap::read_first_word(test.cap(), block) == 7);
    RawHeap::release_address(test.cap(), block);
}

// The takes after the start come from the spaces, so no take would use the pages of a span on a stack again.
void spans_beside_the_start_go_back(TestRunnerCtx const& test) {
    using ::foundation::heap::LargeTesting;
    run_in_child(test, [&test] noexcept {
        CRUCIBLE_TEST_ASSERT(test, LargeTesting::leave_range_start(test.cap()));
        std::size_t const held = held_bytes();
        alloc::SpanCounts const before = alloc::process_span_counts();
        use_each_large_door(test, 64);
        alloc::SpanCounts const after = alloc::process_span_counts();
        CRUCIBLE_TEST_ASSERT(test, after.fresh_maps == before.fresh_maps + 3 && after.unmaps == before.unmaps + 3);
        CRUCIBLE_TEST_ASSERT(test, after.stack_gives == before.stack_gives && held_bytes() == held);
        CRUCIBLE_TEST_ASSERT(test, LargeTesting::take_back_range_start(test.cap()));
        use_each_large_door(test, 0);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_span_counts().fresh_maps == after.fresh_maps);
    });
    run_in_child(test, [&test] noexcept {
        LargeTesting::close_large_range(test.cap());
        alloc::SpanCounts const before = alloc::process_span_counts();
        use_each_large_door(test, 64);
        alloc::SpanCounts const after = alloc::process_span_counts();
        CRUCIBLE_TEST_ASSERT(test, after.stack_gives == before.stack_gives + 3 && after.unmaps == before.unmaps);
    });
    pass(test, "  spans_beside_the_start_go_back: PASSED\n");
}

}  // namespace

// True when the test runs under qemu-user (test/foundation/CMakeLists.txt sets
// the definition).  qemu-user takes a limit of the address space and ignores
// it, so no request of a limited child fails there.
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    // ThreadSanitizer starts no thread in the child of a process that had threads, so these cases come first.
    spans_beside_the_start_go_back(test);
    take_waits_for_the_start_of_another_thread(test);
    threads_start_with_large_blocks(test);
    if (kIsUnderEmulator) {
        core::report(core::Sink::Err, "refused_table_reaches_each_door: SKIPPED (qemu-user ignores a limit of the "
                                      "address space, so the host refuses no table)\n");
    } else {
        refused_table_reaches_each_door(test);
    }
    block_past_the_host_is_refused(test);
    owners_around_the_largest_slot(test);
    other_owners_past_the_largest_slot(test);
    written_blocks_come_back_zeroed(test);
    blocks_end_on_another_thread(test);
    child_ends_the_blocks_of_its_parent(test);
    wrong_releases_end_the_process(test);
    constant_layouts_use_the_bin(test);
    boxes_past_a_bin(test);
    box_ends_on_another_thread(test);
    local_boxes_use_the_bin(test);
    local_boxes_past_a_bin(test);
    wrong_constant_releases_end_the_process(test);
    pass(test, "test_heap_door_on_hearth: PASSED\n");
    return 0;
}
