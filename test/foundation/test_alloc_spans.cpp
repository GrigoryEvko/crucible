// The huge spans of foundation/alloc/Spans.h: the node stacks of a span
// source of the test, and the mint of the span source of the process.
//
//   - A span of each class, 2 MiB to 1 GiB, lies at a whole count of 2 MiB,
//     holds the bytes of its request, and reads zero fresh.
//   - A span that a stack gives again reads zero, at the address of the span
//     that ended, and a request of 3 MiB takes the span of the 4 MiB class.
//   - A take and an end of one size 1000 times map one time: each later take
//     comes from the stack.
//   - A request past kMaxBlockBytes gives layout_too_large with no mapping.
//     A span past 1 GiB and an interleaved span are mappings of their own,
//     and their end unmaps them.
//   - The tag of a head refuses a stale head: a pop, a push of the same
//     record, and one step of a take from the head of before.
//   - Eight threads take and end spans of one class on one node at the same
//     time: no span has two owners, and the counts agree with the takes.
//   - A span on a stack is poisoned in a build with AddressSanitizer, so a
//     read of it after its end dies with a report, and a take unpoisons it.
//   - mint_node_span takes a span of the source of the process.
//   - A registry with each record live refuses each later take with
//     out_of_memory, and its bump stays at its count of records, so no run
//     of refused takes wraps it back to a live record.
//   - A fresh span is advised MADV_NOHUGEPAGE (the VmFlags of its record in
//     /proc/self/smaps).
//   - The proof of the record of a span ends with the span, also when a later
//     take gives the record a new life.
//   - The address of a span names its record from the first take to the
//     unmap, and only the address of its first byte does.  The first span
//     reserves the unit table.  A take of a process with no room for the
//     table gives the error span_table_refused, and it keeps no mapping.
//   - A take whose commit the kernel refuses gives out_of_memory, and its record serves
//     the next take.
//   - A take whose mapping the kernel refuses gets the smallest free span that fits,
//     of any class and any node.  When none fits, it unmaps as many free spans as its
//     mapping needs, and no span when each unmap together would not make the room.
//   - Eight threads map and unmap spans at the same time, and each fresh span
//     finds the entry of its unit empty.
//   - take_unwritten gives an UnwrittenSpan and writes no byte of a span from a
//     stack.  Its count of the old bytes is the whole request there, and zero for a
//     fresh span.  zeroed() gives a NodeSpan whose bytes read zero.
//   - take_unwritten_huge writes one page of each whole unit of the named bytes of a fresh
//     span, and no page past them.  It leaves no advice for huge pages on the span, and it
//     writes no byte of a span from a stack.

#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Spans.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/Pages.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/os/Errno.h>
#include <foundation/os/MemoryLevel.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../door_keys.h"
#include "../filtered_call.h"
#include "../test_part.h"
#include "filled_run.h"
#include "limited_child.h"
#include "smaps_record.h"

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

constexpr std::size_t kTestRecords = 4096;
constexpr std::size_t kPageBytes = 4096;
constexpr std::size_t kMiB = std::size_t{1} << 20;
constexpr std::size_t kOneSizeRounds = 100;
constexpr std::size_t kThreadRounds = 500;

// The node 0 of the host: each host has it, so a span of a test binds to it.
// The stacks of node 0 are at the position 0 of a source.
constexpr os::NumaNodeId kNodeZero = os::NumaNodeId::constant<0>();
constexpr alloc::NodeStackIndex kNodeZeroStacks{core::StaticIndex<0>{}};

[[nodiscard]] alloc::SpanRequest request_of(std::size_t bytes) noexcept {
    return alloc::SpanRequest{core::ByteCount{bytes}, os::Placement::on_node(kNodeZero)};
}

// The set of node 0.
[[nodiscard]] os::NumaNodeSet set_of_node_zero() noexcept {
    os::NumaNodeSet nodes{};
    nodes.set(kNodeZero);
    return nodes;
}

[[nodiscard]] alloc::SpanClass class_at(std::size_t index) noexcept {
    return alloc::SpanClass::check(index).expect("a class of the stacks");
}

[[nodiscard]] alloc::SpanRegistry fresh_registry() noexcept {
    return alloc::reserve_span_registry(core::ElementCount{kTestRecords}).expect("the host reserves a registry");
}

// True when the first byte of each step of the view, and its last byte, read
// zero.  Complexity: one read for each step.
[[nodiscard]] bool reads_zero_each(core::View<std::uint8_t> bytes, std::size_t step) noexcept {
    bool is_zero = true;
    for (std::size_t offset = 0; offset < bytes.size(); offset += step) {
        is_zero = is_zero && *bytes.get(offset).expect("an offset of the span") == 0;
    }
    return is_zero && *bytes.get(bytes.size() - 1).expect("the last byte") == 0;
}

// True when the byte of each page of the view, and its last byte, read zero:
// the check of a span that a stack gave again, whose pages each held a stamp.
[[nodiscard]] bool reads_zero(core::View<std::uint8_t> bytes) noexcept { return reads_zero_each(bytes, kPageBytes); }

// Writes the value at the byte of each page of the view.
void stamp(core::View<std::uint8_t> bytes, std::uint8_t value) noexcept {
    for (std::size_t offset = 0; offset < bytes.size(); offset += kPageBytes) {
        *bytes.get(offset).expect("an offset of the span") = value;
    }
}

void each_class_is_aligned_and_zero(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    for (std::size_t index = 0; index < alloc::kSpanClassCount; ++index) {
        std::size_t const bytes = alloc::span_class_bytes(class_at(index)).raw();
        alloc::NodeSpan span = source.take(request_of(bytes)).expect("a span of the class");
        CRUCIBLE_TEST_ASSERT(test, span.address() % core::kHugePageBytes.raw() == 0);
        CRUCIBLE_TEST_ASSERT(test, span.size().raw() == bytes);
        // A fresh span holds the zero pages of the kernel.  One read of each
        // unit keeps the shadow of ThreadSanitizer small for 2 GiB of spans.
        CRUCIBLE_TEST_ASSERT(test, reads_zero_each(span.view(), core::kHugePageBytes.raw()));
    }
    alloc::SpanCounts const counts = source.counts();
    CRUCIBLE_TEST_ASSERT(test, counts.fresh_maps == alloc::kSpanClassCount && counts.stack_takes == 0);
    CRUCIBLE_TEST_ASSERT(test, counts.stack_gives == alloc::kSpanClassCount && counts.unmaps == 0);
    for (std::size_t index = 0; index < alloc::kSpanClassCount; ++index) {
        CRUCIBLE_TEST_ASSERT(test, source.held_on(kNodeZeroStacks, class_at(index)).raw() == 1);
    }
    pass(test, "  each_class_is_aligned_and_zero: PASSED\n");
}

// The starts of the fresh spans that a source gives in a row differ modulo
// 64 MiB, so a copy between two of them meets no way tag of a first cache (the
// places of spans of foundation/os/PageSource.h).  The first two stand the
// bytes of the unit table further apart.
void fresh_spans_in_a_row_start_apart(TestRunnerCtx const& test) {
    constexpr std::size_t kSpansInRow = 8;
    constexpr std::size_t kSpanBytes = 64 * kMiB;
    alloc::SpanSource source{fresh_registry()};
    core::FixedList<alloc::NodeSpan, kSpansInRow> spans{};
    std::uintptr_t before = 0;
    for (std::size_t index = 0; index < kSpansInRow; ++index) {
        alloc::NodeSpan span = source.take(request_of(kSpanBytes)).expect("a span of 64 MiB");
        std::uintptr_t const start = span.address();
        CRUCIBLE_TEST_ASSERT(test, index == 0 || start % kSpanBytes != before % kSpanBytes);
        before = start;
        static_cast<void>(spans.append(std::move(span)).expect("the list has room for each span"));
    }
    CRUCIBLE_TEST_ASSERT(test, source.counts().fresh_maps == kSpansInRow);
    pass(test, "  fresh_spans_in_a_row_start_apart: PASSED\n");
}

// The proof of the record of a span is live while the span lives, and it
// reads as ended after the end of the span, also when a later take gives the
// same record a new life.  The proof of the new life differs from the old
// proof only in its generation.
void ended_span_ends_its_proof(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    std::size_t const bytes = core::kHugePageBytes.raw();
    core::Option<alloc::SpanChecked> first{};
    {
        alloc::NodeSpan const span = source.take(request_of(bytes)).expect("a span of one unit");
        first = core::Option<alloc::SpanChecked>::some(span.checked());
    }
    alloc::SpanChecked const old = std::move(first).expect("the first span gave a proof");
    CRUCIBLE_TEST_ASSERT(test, !source.is_live(old));
    alloc::NodeSpan const again = source.take(request_of(bytes)).expect("a span of one unit from the stack");
    alloc::SpanChecked const fresh = again.checked();
    CRUCIBLE_TEST_ASSERT(test, source.counts().stack_takes == 1 && fresh.index() == old.index());
    CRUCIBLE_TEST_ASSERT(test, source.is_live(fresh) && !source.is_live(old) && !(fresh == old));
    CRUCIBLE_TEST_ASSERT(test, fresh.generation() == alloc::next_generation(old.generation()));
    pass(test, "  ended_span_ends_its_proof: PASSED\n");
}

// A fresh span is advised MADV_NOHUGEPAGE, so no fault of a client in it
// compacts, and khugepaged does not collapse it.
void fresh_span_is_advised_no_huge(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    alloc::NodeSpan const span = source.take(request_of(core::kHugePageBytes.raw())).expect("a span of one unit");
    CRUCIBLE_TEST_ASSERT(test, source.counts().fresh_maps == 1);
    CRUCIBLE_TEST_ASSERT(test, ::crucible::test::advice_of_mapping(test, span.address())
                                   == ::crucible::test::MappingAdvice::no_huge);
    pass(test, "  fresh_span_is_advised_no_huge: PASSED\n");
}

// A fresh span holds no unit that a census measured huge, and a take of a
// huge class, which finds no span of huge pages, counts a miss of the huge
// stack.  A class past 64 units has no huge stack, so its take counts none.
// A fresh span goes back to the stack of its class, so the next take of the
// class misses the huge stack again and takes it from there.
void fresh_span_holds_no_huge_unit(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    {
        alloc::NodeSpan const span = source.take(request_of(core::kHugePageBytes.raw())).expect("a span of one unit");
        CRUCIBLE_TEST_ASSERT(test, span.huge_units().size() == 0);
    }
    alloc::NodeSpan const again = source.take(request_of(core::kHugePageBytes.raw())).expect("a span of one unit");
    CRUCIBLE_TEST_ASSERT(test, again.huge_units().size() == 0);
    alloc::NodeSpan const past = source.take(request_of(256 * kMiB)).expect("a span of 128 units");
    CRUCIBLE_TEST_ASSERT(test, past.huge_units().size() == 0);
    alloc::SpanCounts const counts = source.counts();
    CRUCIBLE_TEST_ASSERT(test, counts.huge_misses == 2 && counts.huge_takes == 0 && counts.feeds == 0);
    CRUCIBLE_TEST_ASSERT(test, counts.fresh_maps == 2 && counts.stack_takes == 1);
    pass(test, "  fresh_span_holds_no_huge_unit: PASSED\n");
}

void stacked_span_reads_zero(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    std::uintptr_t first_address = 0;
    {
        alloc::NodeSpan span = source.take(request_of(16 * kMiB)).expect("a span of 16 MiB");
        first_address = span.address();
        stamp(span.view(), 0xA5);
    }
    alloc::NodeSpan again = source.take(request_of(16 * kMiB)).expect("a span of 16 MiB");
    CRUCIBLE_TEST_ASSERT(test, again.address() == first_address && reads_zero(again.view()));
    // A request of 3 MiB takes the class of 4 MiB, and sees its own bytes.
    std::uintptr_t small_address = 0;
    {
        alloc::NodeSpan span = source.take(request_of(4 * kMiB)).expect("a span of 4 MiB");
        small_address = span.address();
        stamp(span.view(), 0x5A);
    }
    alloc::NodeSpan part = source.take(request_of(3 * kMiB)).expect("a span of 3 MiB");
    CRUCIBLE_TEST_ASSERT(test, part.address() == small_address && part.size().raw() == 3 * kMiB);
    CRUCIBLE_TEST_ASSERT(test, reads_zero(part.view()));
    alloc::SpanCounts const counts = source.counts();
    CRUCIBLE_TEST_ASSERT(test, counts.fresh_maps == 2 && counts.stack_takes == 2);
    pass(test, "  stacked_span_reads_zero: PASSED\n");
}

// The bytes around the start of a clear past the caches: a request of one byte
// less, which the take clears through them, of the start itself, and of the
// start with a tail that is no whole line.  Each byte of the request reads
// zero after the last owner wrote each byte.  A host with no start, or with one
// past the largest request of the test, clears each request through the
// caches, so the test takes the start of 32 MiB of a cache of 16 MiB there.
void cleared_span_reads_zero_at_each_byte(TestRunnerCtx const& test) {
    constexpr std::size_t kMostStart = 64 * kMiB;
    std::size_t const host_start = os::memory_clear_bytes();
    std::size_t const start = host_start <= kMostStart ? host_start : 32 * kMiB;
    alloc::SpanSource source{fresh_registry()};
    for (std::size_t const bytes : core::FixedArray<std::size_t, 3>{start - 1, start, start + 4097}) {
        {
            alloc::NodeSpan span = source.take(request_of(bytes)).expect("a span at the start of a clear");
            core::fill(span.view(), std::uint8_t{0xA5});
        }
        alloc::SpanCounts const before = source.counts();
        alloc::NodeSpan again = source.take(request_of(bytes)).expect("a span at the start of a clear");
        CRUCIBLE_TEST_ASSERT(test, source.counts().stack_takes == before.stack_takes + 1);
        CRUCIBLE_TEST_ASSERT(test, again.view().size() == bytes && ::crucible::test::holds_only(again.view(), 0));
    }
    pass(test, "  cleared_span_reads_zero_at_each_byte: PASSED\n");
}

void one_size_maps_one_time(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    for (std::size_t round = 0; round < kOneSizeRounds; ++round) {
        alloc::NodeSpan span = source.take(request_of(8 * kMiB)).expect("a span of 8 MiB");
        *span.view().get(0).expect("the first byte") = 1;
    }
    alloc::SpanCounts const counts = source.counts();
    CRUCIBLE_TEST_ASSERT(test, counts.fresh_maps == 1 && counts.stack_takes == kOneSizeRounds - 1);
    CRUCIBLE_TEST_ASSERT(test, counts.stack_gives == kOneSizeRounds && counts.unmaps == 0);
    CRUCIBLE_TEST_ASSERT(test, source.held_on(kNodeZeroStacks, class_at(2)).raw() == 1);
    pass(test, "  one_size_maps_one_time: PASSED\n");
}

void sizes_past_the_classes(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    core::Result<alloc::NodeSpan, alloc::AllocError> const too_large =
        source.take(request_of(alloc::kMaxBlockBytes + 1));
    CRUCIBLE_TEST_ASSERT(test, too_large.is_err()
                                   && too_large.err().value_or(alloc::AllocError::out_of_memory)
                                          == alloc::AllocError::layout_too_large);
    CRUCIBLE_TEST_ASSERT(test, source.counts().fresh_maps == 0);
    {
        alloc::NodeSpan span = source.take(request_of(alloc::kLargestClassedSpanBytes + 1)).expect("a span past 1 GiB");
        CRUCIBLE_TEST_ASSERT(test, span.address() % core::kHugePageBytes.raw() == 0);
        CRUCIBLE_TEST_ASSERT(test, span.size().raw() == alloc::kLargestClassedSpanBytes + 1);
    }
    {
        alloc::SpanRequest const interleaved{core::kHugePageBytes, os::Placement::interleaved(set_of_node_zero())};
        alloc::NodeSpan span = source.take(interleaved).expect("an interleaved span");
        CRUCIBLE_TEST_ASSERT(test, reads_zero(span.view()));
    }
    alloc::SpanCounts const counts = source.counts();
    CRUCIBLE_TEST_ASSERT(test, counts.fresh_maps == 2 && counts.unmaps == 2 && counts.stack_gives == 0);
    pass(test, "  sizes_past_the_classes: PASSED\n");
}

// The address word of a byte of a span.
[[nodiscard]] alloc::AddressWord word_at(std::uintptr_t address) noexcept {
    return alloc::AddressWord{std::uint64_t{address}};
}

// The proof of the record of the span that starts at the address, against a
// proof of the test.
[[nodiscard]] bool names(alloc::SpanSource const& source, std::uintptr_t address,
                         alloc::SpanChecked const& expected) noexcept {
    return source.record_at(word_at(address))
        .match([&expected](alloc::SpanChecked found) noexcept { return found == expected; },
               []() noexcept { return false; });
}

// The first span of a source reserves the unit table, and a refused take
// reserves none.  The address of the first byte of a span names its record.
// No other byte of the span does, in its first unit and past it, and no
// address past the units does.  A span on a stack keeps its entry, and the
// proof there is not the proof of the life that ended.  The end of a span
// that the give unmaps empties its entry.
void address_names_its_record(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    CRUCIBLE_TEST_ASSERT(test, source.take(request_of(alloc::kMaxBlockBytes + 1)).is_err());
    CRUCIBLE_TEST_ASSERT(test, !source.has_unit_table() && source.record_at(word_at(4 * kMiB)).is_none());
    std::uintptr_t address = 0;
    {
        alloc::NodeSpan const span = source.take(request_of(4 * kMiB)).expect("a span of two units");
        address = span.address();
        CRUCIBLE_TEST_ASSERT(test, source.has_unit_table() && names(source, address, span.checked()));
        CRUCIBLE_TEST_ASSERT(test, source.record_at(word_at(address + 1)).is_none());
        CRUCIBLE_TEST_ASSERT(test, source.record_at(word_at(address + 2 * kMiB)).is_none());
        CRUCIBLE_TEST_ASSERT(test, source.record_at(word_at(~std::uintptr_t{0})).is_none());
    }
    CRUCIBLE_TEST_ASSERT(test, source.record_at(word_at(address)).is_some());
    {
        alloc::NodeSpan const again = source.take(request_of(4 * kMiB)).expect("the span from the stack");
        CRUCIBLE_TEST_ASSERT(test, again.address() == address && names(source, address, again.checked()));
    }
    {
        alloc::SpanRequest const interleaved{core::kHugePageBytes, os::Placement::interleaved(set_of_node_zero())};
        alloc::NodeSpan const span = source.take(interleaved).expect("an interleaved span");
        address = span.address();
        CRUCIBLE_TEST_ASSERT(test, names(source, address, span.checked()));
    }
    CRUCIBLE_TEST_ASSERT(test, source.counts().unmaps == 1 && source.record_at(word_at(address)).is_none());
    pass(test, "  address_names_its_record: PASSED\n");
}

// Eight threads map and unmap spans of the source of the process at the same
// time, so the kernel gives the range of one thread to another one.  Each
// fresh span finds the entry of its unit empty, and each end finds its own
// record there, or the source ends the process.  The first spans of the
// process also race for the reservation of the table.
void threads_map_the_ranges_of_each_other(TestRunnerCtx const& test) {
    alloc::SpanCounts const before = alloc::process_span_counts();
    auto const body_of = [] noexcept {
        return [] noexcept {
            auto const context = ::foundation::effects::testing::test();
            bool is_sound = true;
            for (std::size_t round = 0; round < kThreadRounds; ++round) {
                alloc::SpanRequest const request{core::kHugePageBytes, os::Placement::interleaved(set_of_node_zero())};
                alloc::NodeSpan const span =
                    alloc::mint_node_span(context.alloc, request).expect("an interleaved span");
                is_sound = is_sound && span.address() % core::kHugePageBytes.raw() == 0;
            }
            return is_sound;
        };
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, body_of(), body_of(), body_of(),
                                                   body_of(), body_of(), body_of(), body_of(), body_of())
                            .expect("the host starts the threads of the test");
    bool const is_each_sound = values.at(::fixy::index<0>()) && values.at(::fixy::index<1>())
                            && values.at(::fixy::index<2>()) && values.at(::fixy::index<3>())
                            && values.at(::fixy::index<4>()) && values.at(::fixy::index<5>())
                            && values.at(::fixy::index<6>()) && values.at(::fixy::index<7>());
    CRUCIBLE_TEST_ASSERT(test, is_each_sound);
    alloc::SpanCounts const after = alloc::process_span_counts();
    CRUCIBLE_TEST_ASSERT(test, after.fresh_maps - before.fresh_maps == 8 * kThreadRounds);
    CRUCIBLE_TEST_ASSERT(test, after.unmaps - before.unmaps == 8 * kThreadRounds);
    pass(test, "  threads_map_the_ranges_of_each_other: PASSED\n");
}

// The address space that the child of the next test can still take: room for
// a span of 16 MiB, and none for the unit table.  The takes of the child
// would need more than that room if one of them kept its mapping.
constexpr core::ByteCount kRoomOfOneSpan{64 * kMiB};
constexpr std::size_t kRefusedTables = 32;

// A take of a process with no address space for the unit table gives the error
// that names the table, and the process goes on.  Each such take gives its
// mapping and its record back, so many of them use one record and leave room
// for the next one.
void refused_unit_table_gives_an_error(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    ::fixy::process::ChildReport const report =
        ::crucible::test::run_under_limit_as_is(test, kRoomOfOneSpan, [&test, &source] noexcept {
            for (std::size_t round = 0; round < kRefusedTables; ++round) {
                CRUCIBLE_TEST_ASSERT(
                    test, source.take(request_of(16 * kMiB)).is_err_and([](alloc::AllocError error) noexcept {
                        return error == alloc::AllocError::span_table_refused;
                    }));
            }
            alloc::SpanCounts const counts = source.counts();
            CRUCIBLE_TEST_ASSERT(test, counts.built_records == 1 && counts.fresh_maps == 0 && counts.unmaps == 0);
            CRUCIBLE_TEST_ASSERT(test, !source.has_unit_table());
        });
    ::crucible::test::require_clean_exit(test, report);
    CRUCIBLE_TEST_ASSERT(test, source.take(request_of(16 * kMiB)).is_ok() && source.has_unit_table());
    pass(test, "  refused_unit_table_gives_an_error: PASSED\n");
}

// A room that no span fits.  A reserve of a span maps its bytes and, for a moment, one period of
// the places of spans less one page.
constexpr core::ByteCount kRoomOfNoSpan{16 * kMiB};
static_assert(kRoomOfNoSpan < os::kSpanPlacePeriod);

[[nodiscard]] bool is_out_of_memory(core::Result<alloc::NodeSpan, alloc::AllocError> const& taken) noexcept {
    return taken.is_err_and([](alloc::AllocError error) noexcept { return error == alloc::AllocError::out_of_memory; });
}

// The kernel refuses the commit of each span of 16 MiB.  Each such take gives its record back, so the
// next one uses the same record, and so does a take of a different size, which gets a span.
void refused_commit_gives_an_error(TestRunnerCtx const& test) {
    constexpr std::size_t kRefusedBytes = 16 * kMiB;
    alloc::SpanSource source{fresh_registry()};
    auto const body = [&test, &source]() noexcept {
        if (!::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::mprotect,
                                            .argument = ::crucible::test::CallArgument::second,
                                            .value = kRefusedBytes,
                                            .error = core::some(os::Errno::enomem)})) {
            core::report(core::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
            return;
        }
        for (std::size_t round = 0; round < 2; ++round)
            CRUCIBLE_TEST_ASSERT(test, is_out_of_memory(source.take(request_of(kRefusedBytes))));
        CRUCIBLE_TEST_ASSERT(test, source.counts().built_records == 1 && source.counts().fresh_maps == 0);
        alloc::NodeSpan span = source.take(request_of(4 * kMiB)).expect("the kernel commits 4 MiB");
        CRUCIBLE_TEST_ASSERT(test, reads_zero(span.view()) && source.counts().built_records == 1);
    };
    ::fixy::process::Child child = ::fixy::process::spawn_child(test, body).expect("the test starts a child");
    ::crucible::test::require_clean_exit(
        test, ::fixy::process::wait(std::move(child)).expect("the test waits for its child"));
    pass(test, "  refused_commit_gives_an_error: PASSED\n");
}

// The stacks of node 0 hold a span of 8, of 32 and of 64 MiB, and the kernel refuses each mapping.
// A take of 20 MiB for node 1 gets the span of 32 MiB, and a second one gets the span of 64 MiB.
// Each reads zero, and it goes back to its own stack.
void free_span_serves_before_a_refusal(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    std::uintptr_t middle = 0;
    std::uintptr_t large = 0;
    {
        alloc::NodeSpan first = source.take(request_of(64 * kMiB)).expect("a span of 64 MiB");
        alloc::NodeSpan second = source.take(request_of(32 * kMiB)).expect("a span of 32 MiB");
        alloc::NodeSpan const third = source.take(request_of(8 * kMiB)).expect("a span of 8 MiB");
        stamp(first.view(), 0xA5);
        stamp(second.view(), 0xA5);
        large = first.address();
        middle = second.address();
    }
    alloc::SpanRequest const far{core::ByteCount{20 * kMiB}, os::Placement::on_node(os::NumaNodeId::constant<1>())};
    ::fixy::process::ChildReport const report =
        ::crucible::test::run_under_limit_as_is(test, kRoomOfNoSpan, [&test, &source, middle, large, far] noexcept {
            {
                alloc::NodeSpan near_fit = source.take(far).expect("the free span of 32 MiB");
                CRUCIBLE_TEST_ASSERT(test, near_fit.address() == middle && near_fit.size() == far.bytes);
                alloc::NodeSpan last_fit = source.take(far).expect("the free span of 64 MiB");
                CRUCIBLE_TEST_ASSERT(test, last_fit.address() == large && last_fit.size() == far.bytes);
                CRUCIBLE_TEST_ASSERT(test, reads_zero(near_fit.view()) && reads_zero(last_fit.view()));
                CRUCIBLE_TEST_ASSERT(test, source.held_on(kNodeZeroStacks, class_at(2)).raw() == 1);
            }
            CRUCIBLE_TEST_ASSERT(test, source.held_on(kNodeZeroStacks, class_at(4)).raw() == 1);
            CRUCIBLE_TEST_ASSERT(test, source.held_on(kNodeZeroStacks, class_at(5)).raw() == 1);
            alloc::SpanCounts const counts = source.counts();
            CRUCIBLE_TEST_ASSERT(test, counts.fresh_maps == 3 && counts.stack_takes == 2 && counts.unmaps == 0);
        });
    ::crucible::test::require_clean_exit(test, report);
    pass(test, "  free_span_serves_before_a_refusal: PASSED\n");
}

constexpr std::size_t kSmallSpans = 64;

// Puts kSmallSpans free spans of 4 MiB on the stack of node 0 of the source.
void free_small_spans(alloc::SpanSource& source) noexcept {
    core::FixedList<alloc::NodeSpan, kSmallSpans> spans{};
    for (std::size_t index = 0; index < kSmallSpans; ++index) {
        alloc::NodeSpan span = source.take(request_of(4 * kMiB)).expect("a span of 4 MiB");
        static_cast<void>(spans.append(std::move(span)).expect("the list has room for each span"));
    }
}

// No free span fits a take of 60 MiB, whose span has 64 MiB.  Its mapping needs that room and one
// period of the places, and the unmaps end at the span that gives the room.  A sanitizer can map
// some memory of its own in that time, so the test accepts two spans more.  A take of 900 MiB
// would not fit after an unmap of each other span, so it unmaps none.
void small_free_spans_make_room(TestRunnerCtx const& test) {
    constexpr std::size_t kNeeded =
        (64 * kMiB + os::kSpanPlacePeriod.raw() - kRoomOfNoSpan.raw() + (4 * kMiB - 1)) / (4 * kMiB);
    alloc::SpanSource source{fresh_registry()};
    free_small_spans(source);
    ::fixy::process::ChildReport const report =
        ::crucible::test::run_under_limit_as_is(test, kRoomOfNoSpan, [&test, &source] noexcept {
            alloc::NodeSpan span = source.take(request_of(60 * kMiB)).expect("a span of 60 MiB");
            CRUCIBLE_TEST_ASSERT(test, reads_zero(span.view()));
            std::uint64_t const gone = source.counts().unmaps;
            CRUCIBLE_TEST_ASSERT(test, gone >= kNeeded && gone <= kNeeded + 2);
            CRUCIBLE_TEST_ASSERT(test, source.held_on(kNodeZeroStacks, class_at(1)).raw() == kSmallSpans - gone);
            CRUCIBLE_TEST_ASSERT(test, is_out_of_memory(source.take(request_of(900 * kMiB))));
            CRUCIBLE_TEST_ASSERT(test, source.counts().unmaps == gone);
            CRUCIBLE_TEST_ASSERT(test, source.held_on(kNodeZeroStacks, class_at(1)).raw() == kSmallSpans - gone);
        });
    ::crucible::test::require_clean_exit(test, report);
    pass(test, "  small_free_spans_make_room: PASSED\n");
}

// A request of more bytes than the memory and the swap of the host unmaps no free span.  A kernel
// with vm.overcommit_memory=0 refuses its commit, whatever the process unmaps, although it admits a
// commit of the request less the free bytes.  A kernel with another policy can give the span.
void request_past_the_host_keeps_the_free_spans(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    free_small_spans(source);
    std::size_t const host = os::read_host_memory().expect("the kernel tells the memory of the host").raw();
    CRUCIBLE_TEST_ASSERT(test, host > kMiB);
    if (host >= alloc::kMaxBlockBytes) {
        core::report(core::Sink::Err, "[skipped] no block is larger than the memory and the swap of the host\n");
        return;
    }
    static_cast<void>(source.take_unwritten(request_of(host + 1)));
    CRUCIBLE_TEST_ASSERT(test, source.held_on(kNodeZeroStacks, class_at(1)).raw() == kSmallSpans);
    pass(test, "  request_past_the_host_keeps_the_free_spans: PASSED\n");
}

// A plain take writes no byte.  The bytes of the owner before stay, and the span tells
// how many of its bytes can be such ones.  zeroed() clears them, and a clear of a fresh
// span has nothing to do.  An UnwrittenSpan gives its span back as a NodeSpan does.
void plain_take_writes_no_byte(TestRunnerCtx const& test) {
    constexpr std::uint64_t kOldWord = 0xA5A5A5A5A5A5A5A5;
    ::foundation::effects::Test const grant = ::foundation::effects::testing::test();
    // The words of the request that still hold the old word.  Complexity: linear in the bytes.
    auto const old_words_in = [&grant](alloc::UnwrittenSpan const& span) noexcept {
        std::size_t found = 0;
        for (std::size_t offset = 0; offset < span.size().raw(); offset += sizeof(kOldWord)) {
            alloc::AddressWord const place{std::uint64_t{span.address()} + offset};
            found += std::size_t{::foundation::heap::RawHeap::read_first_word(grant, place) == kOldWord};
        }
        return found;
    };
    alloc::SpanSource source{fresh_registry()};
    {
        alloc::UnwrittenSpan fresh = source.take_unwritten(request_of(8 * kMiB)).expect("a span of 8 MiB");
        CRUCIBLE_TEST_ASSERT(test, fresh.old_bytes().raw() == 0 && fresh.size().raw() == 8 * kMiB);
        alloc::NodeSpan span = std::move(fresh).zeroed();
        CRUCIBLE_TEST_ASSERT(test, reads_zero(span.view()));
        core::fill(span.view(), std::uint8_t{0xA5});
    }
    for (std::size_t const bytes : core::FixedArray<std::size_t, 2>{8 * kMiB, 5 * kMiB}) {
        alloc::UnwrittenSpan const again = source.take_unwritten(request_of(bytes)).expect("a span of the class");
        CRUCIBLE_TEST_ASSERT(test, again.old_bytes().raw() == bytes);
        CRUCIBLE_TEST_ASSERT(test, old_words_in(again) == bytes / sizeof(kOldWord));
    }
    alloc::NodeSpan cleared = source.take_unwritten(request_of(8 * kMiB)).expect("a span of 8 MiB").zeroed();
    CRUCIBLE_TEST_ASSERT(test, reads_zero(cleared.view()));
    CRUCIBLE_TEST_ASSERT(test, source.counts().fresh_maps == 1 && source.counts().stack_takes == 3);
    pass(test, "  plain_take_writes_no_byte: PASSED\n");
}

// A take for a thread that writes the first bytes of the span now writes one page of each whole unit of these
// bytes, and no page past them.  The process refuses huge pages for the time of the test, so each written unit
// takes one page of the base size.  The census of the span counts the pages that have a frame.
void huge_take_writes_only_the_named_bytes(TestRunnerCtx const& test) {
    constexpr std::size_t kSpanBytes = 9 * kMiB;
    constexpr ::fixy::InitLoadCtx kStartup{::foundation::effects::testing::init()};
    constexpr auto kPrctl = ::crucible::test::door_key_v<::crucible::test::DoorCall::prctl>;
    // A unit is no huge page on a host with larger pages, so the take writes nothing there.
    if (os::host_page_bytes().raw() != os::kHugeUnitPageBytes) {
        pass(test, "  huge_take_writes_only_the_named_bytes: [skipped] the host has no such huge page\n");
        return;
    }
    // An emulator has no setting for huge pages.
    core::Result<::fixy::pages::ThpSetting, os::Errno> before =
        ::fixy::pages::exchange_thp_setting(kStartup, kPrctl, ::fixy::pages::ThpSetting::refused);
    if (before.is_err()) {
        pass(test, "  huge_take_writes_only_the_named_bytes: [skipped] the host gives no setting for huge pages\n");
        return;
    }
    struct Case {
        std::size_t written_now = 0;
        std::size_t units = 0;
    };
    constexpr core::FixedArray<Case, 7> kCases{
        Case{0, 0},        Case{kMiB, 0},       Case{2 * kMiB, 1},  Case{3 * kMiB, 1},
        Case{5 * kMiB, 2}, Case{kSpanBytes, 4}, Case{64 * kMiB, 4},
    };
    for (Case const& wanted : kCases) {
        // A source of its own gives each case a fresh span, whose bytes read zero with no write of zeroed().
        alloc::SpanSource source{fresh_registry()};
        alloc::NodeSpan const span =
            source.take_unwritten_huge(request_of(kSpanBytes), core::ByteCount{wanted.written_now}, test.cap().block)
                .expect("a span of 9 MiB")
                .zeroed();
        ::fixy::numa::PageNodeCensus const census =
            ::fixy::numa::census_page_nodes(kStartup, span.view()).expect("the kernel gives the node of each page");
        CRUCIBLE_TEST_ASSERT(test, census.pages() - census.pages_without_node() == wanted.units);
    }
    static_cast<void>(::fixy::pages::exchange_thp_setting(kStartup, kPrctl,
                                                          std::move(before).expect("the test above found a setting"))
                          .expect("the process puts its setting back"));
    pass(test, "  huge_take_writes_only_the_named_bytes: PASSED\n");
}

// A huge take leaves no advice for huge pages on a fresh span, whose bytes still read zero.  A span from a stack
// holds its pages already, so the take writes no byte of it.
void huge_take_writes_only_fresh_units(TestRunnerCtx const& test) {
    constexpr std::uint8_t kOldByte = 0xA5;
    alloc::SpanSource source{fresh_registry()};
    std::uintptr_t first_address = 0;
    {
        alloc::UnwrittenSpan fresh =
            source.take_unwritten_huge(request_of(5 * kMiB), core::ByteCount{5 * kMiB}, test.cap().block)
                .expect("a span of 5 MiB");
        first_address = fresh.address();
        CRUCIBLE_TEST_ASSERT(test, fresh.old_bytes().raw() == 0 && fresh.size().raw() == 5 * kMiB);
        ::crucible::test::MappingRecord const record =
            ::crucible::test::record_of_mapping(test, first_address).expect("the record of the span");
        CRUCIBLE_TEST_ASSERT(test, record.advice == ::crucible::test::MappingAdvice::no_huge);
        alloc::NodeSpan span = std::move(fresh).zeroed();
        CRUCIBLE_TEST_ASSERT(test, reads_zero(span.view()));
        core::fill(span.view(), kOldByte);
    }
    // The bytes of the span stay, so the first byte of each unit tells of a write.
    ::foundation::effects::Test const grant = ::foundation::effects::testing::test();
    alloc::UnwrittenSpan const again =
        source.take_unwritten_huge(request_of(5 * kMiB), core::ByteCount{5 * kMiB}, test.cap().block)
            .expect("the span of the stack");
    CRUCIBLE_TEST_ASSERT(test, again.address() == first_address && again.old_bytes().raw() == 5 * kMiB);
    for (std::size_t unit = 0; unit < 2; ++unit) {
        alloc::AddressWord const place{std::uint64_t{first_address} + unit * core::kHugePageBytes.raw()};
        CRUCIBLE_TEST_ASSERT(test, (::foundation::heap::RawHeap::read_first_word(grant, place) & 0xFF) == kOldByte);
    }
    pass(test, "  huge_take_writes_only_fresh_units: PASSED\n");
}

// Two spans go onto the stack.  The test reads the head, takes the top span
// and the one below it, and gives the top span back: the head names the same
// record again, with another tag.  One step of a take from the head of before
// must fail, and the stack keeps the span.  With no tag, that step would swap
// the head as if no other take and give had run.
void tag_refuses_a_stale_head(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    alloc::SpanClass const smallest = class_at(0);
    {
        alloc::NodeSpan first = source.take(request_of(core::kHugePageBytes.raw())).expect("a first span");
        alloc::NodeSpan second = source.take(request_of(core::kHugePageBytes.raw())).expect("a second span");
        CRUCIBLE_TEST_ASSERT(test, first.address() != second.address());
    }
    CRUCIBLE_TEST_ASSERT(test, source.held_on(kNodeZeroStacks, smallest).raw() == 2);
    alloc::StackHead const stale = source.stack_head(kNodeZeroStacks, smallest);
    std::uintptr_t top_address = 0;
    {
        alloc::NodeSpan top = source.take(request_of(core::kHugePageBytes.raw())).expect("the top span");
        alloc::NodeSpan below = source.take(request_of(core::kHugePageBytes.raw())).expect("the span below");
        top_address = top.address();
        CRUCIBLE_TEST_ASSERT(test, below.address() != top_address);
        CRUCIBLE_TEST_ASSERT(test, source.held_on(kNodeZeroStacks, smallest).raw() == 0);
        // The end of the scope gives below back first, then top, so top is
        // the top again.
    }
    CRUCIBLE_TEST_ASSERT(test, source.held_on(kNodeZeroStacks, smallest).raw() == 2);
    CRUCIBLE_TEST_ASSERT(test, source.stack_head(kNodeZeroStacks, smallest) != stale);
    core::Option<alloc::NodeSpan> const refused =
        source.try_take_from(kNodeZeroStacks, smallest, stale, core::kHugePageBytes);
    CRUCIBLE_TEST_ASSERT(test, refused.is_none());
    CRUCIBLE_TEST_ASSERT(test, source.held_on(kNodeZeroStacks, smallest).raw() == 2);
    alloc::NodeSpan again = source.take(request_of(core::kHugePageBytes.raw())).expect("the top span again");
    CRUCIBLE_TEST_ASSERT(test, again.address() == top_address);
    pass(test, "  tag_refuses_a_stale_head: PASSED\n");
}

// Eight threads take and end spans of 2 MiB on node 0 of the source of the
// process.  Each take reads zero at each page, writes the stamp of its thread,
// and reads the stamp back before its end, so a span with two owners shows a
// wrong stamp.  No other thread of the test takes a span at that time, so the
// counts of the process rise by the takes of the eight threads.
void threads_share_one_stack(TestRunnerCtx const& test) {
    alloc::SpanCounts const before = alloc::process_span_counts();
    auto const body_of = [](std::uint8_t stamp_value) noexcept {
        return [stamp_value] noexcept {
            auto const context = ::foundation::effects::testing::test();
            bool is_sound = true;
            for (std::size_t round = 0; round < kThreadRounds; ++round) {
                alloc::NodeSpan span = alloc::mint_node_span(context.alloc, request_of(core::kHugePageBytes.raw()))
                                           .expect("a span of 2 MiB");
                core::View<std::uint8_t> bytes = span.view();
                is_sound = is_sound && reads_zero(bytes);
                stamp(bytes, stamp_value);
                for (std::size_t offset = 0; offset < bytes.size(); offset += kPageBytes) {
                    is_sound = is_sound && *bytes.get(offset).expect("an offset of the span") == stamp_value;
                }
            }
            return is_sound;
        };
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, body_of(1), body_of(2), body_of(3), body_of(4),
                                   body_of(5), body_of(6), body_of(7), body_of(8))
            .expect("the host starts the threads of the test");
    bool const is_each_sound = values.at(::fixy::index<0>()) && values.at(::fixy::index<1>())
                            && values.at(::fixy::index<2>()) && values.at(::fixy::index<3>())
                            && values.at(::fixy::index<4>()) && values.at(::fixy::index<5>())
                            && values.at(::fixy::index<6>()) && values.at(::fixy::index<7>());
    CRUCIBLE_TEST_ASSERT(test, is_each_sound);
    alloc::SpanCounts const after = alloc::process_span_counts();
    std::uint64_t const takes = 8 * kThreadRounds;
    std::uint64_t const fresh = after.fresh_maps - before.fresh_maps;
    CRUCIBLE_TEST_ASSERT(test, fresh + (after.stack_takes - before.stack_takes) == takes);
    CRUCIBLE_TEST_ASSERT(test, after.stack_gives - before.stack_gives == takes);
    CRUCIBLE_TEST_ASSERT(test, fresh <= 8 && after.unmaps == before.unmaps);
    pass(test, "  threads_share_one_stack: PASSED\n");
}

void stacked_span_is_poisoned(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    std::uintptr_t address = 0;
    {
        alloc::NodeSpan span = source.take(request_of(core::kHugePageBytes.raw())).expect("a span of 2 MiB");
        address = span.address();
        CRUCIBLE_TEST_ASSERT(test, !os::is_poisoned_at(address));
    }
    std::uintptr_t const last = address + core::kHugePageBytes.raw() - 1;
    CRUCIBLE_TEST_ASSERT(test, os::is_poisoned_at(address) == os::kPoisonEndsAccess);
    CRUCIBLE_TEST_ASSERT(test, os::is_poisoned_at(last) == os::kPoisonEndsAccess);
    alloc::NodeSpan again = source.take(request_of(core::kHugePageBytes.raw())).expect("the span again");
    CRUCIBLE_TEST_ASSERT(test, again.address() == address && !os::is_poisoned_at(address) && !os::is_poisoned_at(last));
    pass(test, "  stacked_span_is_poisoned: PASSED\n");
}

void mint_takes_from_the_process(TestRunnerCtx const& test) {
    auto const context = ::foundation::effects::testing::test();
    {
        alloc::NodeSpan span =
            alloc::mint_node_span(context.alloc, request_of(4 * kMiB)).expect("a span of the process");
        CRUCIBLE_TEST_ASSERT(test, span.address() % core::kHugePageBytes.raw() == 0 && reads_zero(span.view()));
    }
    core::Result<alloc::NodeSpan, alloc::AllocError> const too_large =
        alloc::mint_node_span(context.alloc, request_of(alloc::kMaxBlockBytes + 1));
    CRUCIBLE_TEST_ASSERT(test, too_large.is_err());
    pass(test, "  mint_takes_from_the_process: PASSED\n");
}

// The refused takes after the registry is full: each one refused with
// out_of_memory.
constexpr std::size_t kRefusedTakes = 1000;

// Takes a span of 2 MiB and holds it in the frame of this call, until the
// registry gives no fresh record.  Then it takes kRefusedTakes more, and gives
// true when each one is refused and the bump of the registry stayed at its
// count of records.  The spans end as the calls return.  Complexity: one frame
// for each record of the registry.
[[nodiscard]] bool fills_then_refuses(alloc::SpanSource& source, std::size_t records, std::size_t held) noexcept {
    return source.take(request_of(2 * kMiB))
        .match(
            [&source, records, held](alloc::NodeSpan span) noexcept {
                bool const is_refused = fills_then_refuses(source, records, held + 1);
                return is_refused && span.size().raw() == 2 * kMiB;
            },
            [&source, records, held](alloc::AllocError error) noexcept {
                bool is_each_refused = error == alloc::AllocError::out_of_memory && held == records;
                for (std::size_t round = 0; round < kRefusedTakes; ++round) {
                    bool const is_refused = source.take(request_of(2 * kMiB))
                                                .match([](alloc::NodeSpan) noexcept { return false; },
                                                       [](alloc::AllocError) noexcept { return true; });
                    is_each_refused = is_each_refused && is_refused;
                }
                return is_each_refused && source.counts().built_records == records;
            });
}

// A registry with each record live refuses a take, and a refused take leaves
// the bump of the registry at its count.  So no run of refused takes wraps the
// bump back to a record that is built and live.
void full_registry_refuses_with_no_bump(TestRunnerCtx const& test) {
    alloc::SpanRegistry registry =
        alloc::reserve_span_registry(core::ElementCount{1}).expect("the host reserves a page");
    std::size_t const records = registry.records().raw();
    alloc::SpanSource source{std::move(registry)};
    CRUCIBLE_TEST_ASSERT(test, fills_then_refuses(source, records, 0));
    // The spans went onto their stack, so a take reuses one with no record.
    alloc::NodeSpan again = source.take(request_of(2 * kMiB)).expect("a span from the stack");
    CRUCIBLE_TEST_ASSERT(test, again.size().raw() == 2 * kMiB && source.counts().built_records == records);
    pass(test, "  full_registry_refuses_with_no_bump: PASSED\n");
}

}  // namespace

namespace {

// The cases of one thread.
void test_cases(TestRunnerCtx const& test) {
    full_registry_refuses_with_no_bump(test);
    each_class_is_aligned_and_zero(test);
    fresh_spans_in_a_row_start_apart(test);
    fresh_span_is_advised_no_huge(test);
    fresh_span_holds_no_huge_unit(test);
    ended_span_ends_its_proof(test);
    stacked_span_reads_zero(test);
    cleared_span_reads_zero_at_each_byte(test);
    one_size_maps_one_time(test);
    sizes_past_the_classes(test);
    address_names_its_record(test);
    refused_unit_table_gives_an_error(test);
    refused_commit_gives_an_error(test);
    free_span_serves_before_a_refusal(test);
    small_free_spans_make_room(test);
    request_past_the_host_keeps_the_free_spans(test);
    plain_take_writes_no_byte(test);
    huge_take_writes_only_the_named_bytes(test);
    huge_take_writes_only_fresh_units(test);
    tag_refuses_a_stale_head(test);
    stacked_span_is_poisoned(test);
    mint_takes_from_the_process(test);
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::crucible::test::TestPart part{};
    if (part.runs("cases")) test_cases(test);
    if (part.runs("maps")) threads_map_the_ranges_of_each_other(test);
    if (part.runs("stack")) threads_share_one_stack(test);
    part.expect_some();
    pass(test, "test_alloc_spans: PASSED\n");
    return 0;
}
