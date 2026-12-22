// The owners of the base on the allocator of the base.
//
// This binary links the arm of src/foundation/os/Heap.cpp that takes each
// block from the allocator of the base (cmake/HeapDoor.cmake).  So each owner
// below takes and releases real slots and real spans.  The sizes lie on the
// two sides of 2 MiB, where a slot ends and a span starts.
//
//   - Each owner class takes and releases a block at the sizes around 2 MiB,
//     at each alignment to 2 MiB.  The first byte lies at the alignment, and a
//     zeroed block reads zero.
//   - An owner writes each byte of a large block and gives it back, on its own
//     thread or on another one.  The next zeroed block of the same span reads
//     zero in each byte.
//   - A block that one thread takes ends on another thread, a slot and a span.
//   - A child of a fork ends the spans that its parent took.
//   - After each test, the process holds no live span.
//   - A release that names a wrong count or a wrong address ends the process.
//   - With no address space for the table of the spans, a door that can fail
//     gives the error span_table_refused, and the plain door ends the process
//     with a text that names the table.
//   - A block of more bytes than the memory and the swap of the host gives the
//     error out_of_memory, and the plain door ends the process.

#include <foundation/AlignedBytes.h>
#include <foundation/Linear.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/Array.h>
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

#include "limited_child.h"

#include <cstddef>
#include <cstdint>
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

// The spans of the source of the process that an owner holds: the takes less
// the gives.  A give onto a stack and a give that unmaps are each one give.
[[nodiscard]] std::uint64_t live_spans() noexcept {
    alloc::SpanCounts const counts = alloc::process_span_counts();
    return counts.fresh_maps + counts.stack_takes + counts.huge_takes - counts.stack_gives - counts.unmaps;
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
        core::HeapArray<std::uint8_t, Align> array = core::mint_heap_array_zeroed<std::uint8_t, Align>(
            alloc_of_test(), core::HeapCount<std::uint8_t, Align>::template constant<Bytes>());
        check_zeroed<Align>(test, array.view());
        array.set(0, kStamp);
        array.set(Bytes - 1, kStamp);
        // Each owner takes its bytes rounded up to the alignment and no more,
        // so an owner of 2 MiB is a slot, and an owner of more is a span.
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

// The spans that a take got from a stack of the source of the process, so an
// owner wrote them before.
[[nodiscard]] std::uint64_t spans_from_a_stack() noexcept {
    alloc::SpanCounts const counts = alloc::process_span_counts();
    return counts.stack_takes + counts.huge_takes;
}

// A zeroed block of Bytes bytes comes from a span that an owner wrote, and
// each of its bytes reads zero.
template <std::size_t Bytes>
void take_zeroed_from_a_written_span(TestRunnerCtx const& test) {
    std::uint64_t const reused = spans_from_a_stack();
    AlignedBytes<64> const block =
        ::foundation::mint_aligned_bytes_zeroed(alloc_of_test(), alloc::BlockBytes<64>::constant<Bytes>());
    CRUCIBLE_TEST_ASSERT(test, spans_from_a_stack() == reused + 1);
    CRUCIBLE_TEST_ASSERT(test, block.size() == Bytes && bytes_not_zero(block) == 0);
}

// The door fills no zeroed block of more than 2 MiB, because the span source
// promises zero in it.  An owner writes each byte of such a block and gives it
// back.  The next zeroed block of the same span reads zero in each byte.
//   - The same thread gives the block back, and another thread does.
//   - A smaller zeroed block of the same span comes between, so the bytes past
//     it keep the stamp.  The next block of the whole span reads zero there.
//   - A slot of 2 MiB, which the door fills itself.
// The span source keeps the free spans of each NUMA node apart, and a take
// asks the node of its thread.  So the calling thread stays on one node.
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

// Runs the case above on a thread that stays on the CPU where this thread runs
// at the call, so the kernel moves it to no other node.
void written_blocks_come_back_zeroed(TestRunnerCtx const& test) {
    ::foundation::algebra::lattices::AffinityMask const one_cpu =
        ::foundation::algebra::lattices::mask_of_cpu(
            ::fixy::sched::read_current_cpu(test).expect("the kernel gives the CPU of this thread"))
            .expect("the CPU of this thread has a mask");
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{.affinity = one_cpu}, []() noexcept {
            reuse_written_blocks(TestRunnerCtx{::foundation::effects::testing::test()});
            return true;
        }).expect("the host starts the thread of the test");
    CRUCIBLE_TEST_ASSERT(test, values.at(::fixy::index<0>()));
    pass(test, "  written_blocks_come_back_zeroed: PASSED\n");
}

using Bytes = core::HeapArray<std::uint8_t, 64>;

[[nodiscard]] Bytes zeroed_bytes(std::size_t count) noexcept {
    return core::mint_heap_array_zeroed<std::uint8_t, 64>(
        alloc_of_test(), core::HeapCount<std::uint8_t, 64>::check(count).expect("a count of the test"));
}

// This thread takes a slot and a span, and another thread ends them.  That
// thread takes a slot and a span too, and this thread ends them.
void blocks_end_on_another_thread(TestRunnerCtx const& test) {
    std::uint64_t const before = live_spans();
    Bytes slot = zeroed_bytes(kUnitBytes);
    Bytes span = zeroed_bytes(kUnitBytes + 1);
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto values =
        ::fixy::thread::run_joined(
            bg, ::fixy::thread::ThreadOptions{},
            [slot = std::move(slot), span = std::move(span)]() mutable noexcept {
                std::size_t const count = slot.size() + span.size();
                slot = zeroed_bytes(1);
                span = zeroed_bytes(1);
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

// A child of a fork ends its own copies of the span and of the slot that the
// parent took, and it takes and ends one more span.  The parent keeps its own.
void child_ends_the_blocks_of_its_parent(TestRunnerCtx const& test) {
    Bytes slot = zeroed_bytes(kUnitBytes);
    Bytes span = zeroed_bytes(2 * kUnitBytes);
    std::uint64_t const held = live_spans();
    fp::Child child = fp::spawn_child(test, [&test, &slot, &span, held] noexcept {
                          slot = zeroed_bytes(1);
                          span = zeroed_bytes(1);
                          CRUCIBLE_TEST_ASSERT(test, live_spans() == held - 1);
                          Bytes const again = zeroed_bytes(2 * kUnitBytes);
                          CRUCIBLE_TEST_ASSERT(test, live_spans() == held && again.size() == 2 * kUnitBytes);
                      }).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    ::crucible::test::require_clean_exit(test, report);
    CRUCIBLE_TEST_ASSERT(test, live_spans() == held && slot.size() == kUnitBytes && span.size() == 2 * kUnitBytes);
    pass(test, "  child_ends_the_blocks_of_its_parent: PASSED\n");
}

// The offset, through a body that the compiler does not see.  With a constant
// offset above zero in sight, GCC refuses the release below at compile time,
// because the heap door names the release of its storage.
[[nodiscard, gnu::noipa]] std::size_t hidden(std::size_t offset) noexcept { return offset; }

// Takes a block of the layout, and gives the address at the offset of its
// first byte back with the bytes.
void take_and_give(alloc::Layout layout, std::size_t offset, core::ByteCount bytes) noexcept {
    using namespace ::foundation::core::detail;
    heap_release_storage_(static_cast<std::uint8_t*>(heap_allocate_(layout)) + hidden(offset), bytes);
}

// A release whose bytes or whose address is wrong ends the process: a slot
// with the count of a span, a span with the count of a slot, a span with more
// bytes than it holds, and an address inside a span.
void wrong_releases_end_the_process(TestRunnerCtx const& test) {
    constexpr alloc::Layout slot = alloc::Layout::of_bytes<4096, 64>();
    constexpr alloc::Layout span = alloc::Layout::of_bytes<2 * kUnitBytes, 64>();
    take_and_give(slot, 0, slot.bytes());
    take_and_give(span, 0, span.bytes());
    expect_dies(
        test, [] noexcept { take_and_give(slot, 0, core::ByteCount{2 * kUnitBytes}); },
        core::TextView{"and no span starts there"});
    expect_dies(
        test, [] noexcept { take_and_give(span, 0, core::ByteCount{4096}); },
        core::TextView{"outside the window of the heap"});
    expect_dies(
        test, [] noexcept { take_and_give(span, 0, core::ByteCount{3 * kUnitBytes}); },
        core::TextView{"so the count of the release is wrong"});
    expect_dies(
        test, [] noexcept { take_and_give(span, kUnitBytes, core::ByteCount{2 * kUnitBytes}); },
        core::TextView{"and no span starts there"});
    pass(test, "  wrong_releases_end_the_process: PASSED\n");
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

}  // namespace

// True when the test runs under qemu-user (test/foundation/CMakeLists.txt sets
// the definition).  qemu-user takes a limit of the address space and ignores
// it, so no request of a limited child fails there.
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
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
    pass(test, "test_heap_door_on_hearth: PASSED\n");
    return 0;
}
