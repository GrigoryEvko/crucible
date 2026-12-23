// The refused takes of the allocator of the base (foundation/alloc/TakeRefusal.h)
// at the owners of the base.
//
// This binary links the arm of src/foundation/os/Heap.cpp that takes each
// block from the allocator of the base (cmake/HeapDoor.cmake).  The target also
// links with the linker option --wrap for each door through which a take asks
// the host: the reserves, the commits and the advice of the page source, and
// the registration of the exit hook of a thread.  A plant in the wrappers
// refuses the requests that a case names.
//
//   - The first take of a process, once for each request that it makes: the
//     host refuses that request each time.  The door that can fail gives its
//     error, and the plain door ends the process with the text of the part.
//     The parts come in the order of the take, and none is missing.
//     With the plant gone, the next take of the same process gets its block,
//     and the process holds one heap, one chunk, one row of fork hooks and one
//     record of a span, as with no refusal.  The case runs for a slot and for
//     a span.
//   - The same with one refused request alone, which the second request of the
//     door serves.
//   - Each table of the root under a limit of the address space that holds the
//     parts before it, and a second take after the limit rises.
//   - The window under four limits: the start takes the largest one that
//     leaves room for its tables and for the process.
//   - A window with no free chunk, and a window whose last chunk ends in the
//     middle of a refill: the take gives each block of the chunk first.  A
//     release then serves the next take.
//   - A heap table with no free heap, on a thread with no heap.
//   - Eight threads start one root while the host refuses each request.  The
//     eighth refused take ends the refusals in the middle of the starts of the
//     other threads, and each thread gets its block in the end.

#include <foundation/AlignedBytes.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/ThreadSlot.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Id.h>
#include <foundation/core/Immortal.h>
#include <foundation/heap/RootTesting.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/PageSource.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>

#include "limited_child.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;

using ::crucible::test::require_clean_exit;
using ::crucible::test::require_death;
using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;

// A request to the host, as a word: its door in the low bits, and the bytes or
// the first byte of its range above them, each a whole count of pages.  The
// reserves and the commit of the ladder of the window are one request, because
// a host that has no room refuses them at each rung.
struct HostRequestTag final {};
using HostRequest = core::Id<HostRequestTag, std::uint64_t>;
constexpr HostRequest kNoRequest{0U};
constexpr HostRequest kWindowLadder{1U};
constexpr HostRequest kReserve{2U};
constexpr HostRequest kReserveReadWrite{3U};
constexpr HostRequest kCommit{4U};
constexpr HostRequest kWipeOnFork{5U};
constexpr HostRequest kThreadExitHook{6U};

[[nodiscard]] constexpr HostRequest request_at(HostRequest door, std::uint64_t place) noexcept {
    return HostRequest{place | door.raw()};
}

// The plant: of the requests to the host since the plant, the wrappers refuse
// the ones from first_refused on, while refusals_left is above zero.  With the
// count kSameRequest, they refuse the request first_refused alone, each time
// that the process makes it: a door asks a second time for the reason, and a
// host that lacks one thing refuses it again.
constinit core::Atomic<std::uint32_t> host_requests{0};
constinit core::Atomic<std::uint32_t> first_refused{0};
constinit core::Atomic<std::uint32_t> refusals_left{0};
constinit core::Atomic<HostRequest> refused_request{kNoRequest};
constexpr std::uint32_t kSameRequest = 0xFFFFFFFFU;
// More refusals than a process of the test makes requests, so the plant
// refuses each request until remove_plant.
constexpr std::uint32_t kEachRequest = kSameRequest - 1;

// 1 from a reserve of the ladder to the next reserve of another part.
constinit core::Atomic<std::uint32_t> is_in_ladder{0};

void plant_refusals(std::uint32_t first, std::uint32_t count) noexcept {
    host_requests.store_release(0);
    first_refused.store_release(first);
    refused_request.store_release(kNoRequest);
    refusals_left.store_release(count);
}

void remove_plant() noexcept { refusals_left.store_release(0); }

// Counts one request to the host, and takes one refusal of the plant for it.
// kNoRequest is a call that the host does not see, so the plant leaves it
// alone.
[[nodiscard]] bool is_refused_by_plant(HostRequest request) noexcept {
    if (request == kNoRequest) return false;
    std::uint32_t const index = host_requests.fetch_add_acq_rel(1);
    std::uint32_t left = refusals_left.load_acquire();
    if (left == kSameRequest) {
        if (index == first_refused.load_acquire()) refused_request.store_release(request);
        return refused_request.load_acquire() == request;
    }
    if (index < first_refused.load_acquire()) return false;
    while (left != 0) {
        core::Result<core::Unit, core::CasRefusal<std::uint32_t>> const taken =
            refusals_left.cas_acq_rel(left, left - 1);
        if (taken.is_ok()) return true;
        left = taken.err().expect("a refused compare-and-swap holds the word that it read").observed;
    }
    return false;
}

// The first bytes of the ranges that the host mapped for reads and writes.  A
// commit of such a range issues no call (Reservation::commit), so the host
// cannot refuse it, and the plant leaves it alone.  A process of the test maps
// two such ranges at each start of the root.
constexpr std::size_t kMostWritableRanges = 256;
constinit core::FixedArray<core::Atomic<std::uint64_t>, kMostWritableRanges> writable_ranges{};
constinit core::Atomic<std::uint32_t> writable_count{0};

using WritableIndex = core::Index<kMostWritableRanges>;

[[nodiscard]] std::uint64_t first_byte_of(os::Reservation const& range) noexcept {
    return range.address_of(range.whole());
}

[[nodiscard]] core::Result<os::Reservation, os::Errno>
note_writable(core::Result<os::Reservation, os::Errno> mapped) noexcept {
    CRUCIBLE_TRY(range, std::move(mapped));
    std::uint64_t const first = first_byte_of(range);
    std::uint32_t const row = writable_count.fetch_add_acq_rel(1);
    writable_ranges.with_element(WritableIndex::check(row).expect("the table holds each writable range of the test"),
                                 [first](core::Atomic<std::uint64_t>& noted) noexcept { noted.store_release(first); });
    return core::Result<os::Reservation, os::Errno>{std::move(range)};
}

[[nodiscard]] bool is_writable(os::Reservation const& range) noexcept {
    std::uint64_t const first = first_byte_of(range);
    for (WritableIndex const row : core::IndexRange<kMostWritableRanges>{}) {
        if (writable_ranges.at(row).load_acquire() == first) return true;
    }
    return false;
}

// The request of each wrapped door.  A reserve also says whether the commits
// after it belong to the ladder of the window.  A reserve of 1 GiB or more at
// the alignment of a page looks for the room beside the window.  It is no part
// of the root, and a refusal of it picks a smaller window, so the plant leaves
// it alone.
[[nodiscard]] HostRequest range_request(core::ByteCount bytes, os::ReserveAlignment alignment) noexcept {
    is_in_ladder.store_release(0);
    bool const is_room = bytes.raw() >= (std::size_t{1} << 30) && alignment == os::ReserveAlignment::page;
    return is_room ? kNoRequest : request_at(kReserve, bytes.raw());
}

[[nodiscard]] HostRequest read_write_request(core::ByteCount bytes) noexcept {
    is_in_ladder.store_release(0);
    return request_at(kReserveReadWrite, bytes.raw());
}

[[nodiscard]] HostRequest ladder_request() noexcept {
    is_in_ladder.store_release(1);
    return kWindowLadder;
}

// The place of a commit is the count of pages of its reservation and the page
// of its first byte in it.  A span that the process asks for again gets the next
// place of a span, so its address does not tell that the request is the same.
[[nodiscard]] HostRequest commit_request(os::Reservation const& owner, os::ReservedRange const& range) noexcept {
    if (is_writable(owner)) return kNoRequest;
    if (is_in_ladder.load_acquire() != 0) return kWindowLadder;
    constexpr int kPagesShift = 35;
    constexpr int kFirstPageShift = 3;
    std::uint64_t const page = owner.page_size().raw();
    std::uint64_t const pages = owner.size().raw() / page;
    os::RangeStart const start = range.start();
    std::uint64_t const first_page = start.value().raw() / page;
    return request_at(kCommit, pages << kPagesShift | first_page << kFirstPageShift);
}

// The answer of a wrapper: the refusal, when the plant refuses the request,
// or what ask gives, which calls the wrapped door.
template <class Ask>
[[nodiscard]] auto answer(HostRequest request, os::Errno refusal, Ask ask) noexcept -> decltype(ask()) {
    if (is_refused_by_plant(request)) return core::err(refusal);
    return ask();
}

// The answer to the registration of an exit hook.  The C library gives ENOMEM,
// 12, when it has no room.
template <class Ask>
[[nodiscard]] int answer_hook(Ask ask) noexcept {
    return is_refused_by_plant(kThreadExitHook) ? 12 : ask();
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[linker-wrap-host-requests]: the linker wrap of the doors to the host refuses the requests of a take")
extern "C" {
core::Result<os::Reservation, os::Errno>
__real__ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    core::ByteCount bytes, os::ReserveAlignment alignment) noexcept;
core::Result<os::Reservation, os::Errno>
__real__ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentENS1_2IdINS0_13ReserveCapTagEmEE(
    core::ByteCount bytes, os::ReserveAlignment alignment, os::ReserveCap cap) noexcept;
core::Result<os::Reservation, os::Errno>
__real__ZN10foundation2os15reserve_countedENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    core::ByteCount bytes, os::ReserveAlignment alignment) noexcept;
core::Result<os::Reservation, os::Errno>
__real__ZN10foundation2os18reserve_read_writeENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    core::ByteCount bytes, os::ReserveAlignment alignment) noexcept;
core::Result<os::CommittedRange, os::Errno>
__real__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(os::Reservation* self,
                                                                     os::ReservedRange const& range) noexcept;
core::Result<core::Unit, os::Errno> __real__ZN10foundation2os11Reservation19advise_wipe_on_forkERKNS0_13ReservedRangeE(
    os::Reservation* self, os::ReservedRange const& range) noexcept;
int __real___cxa_thread_atexit_impl(void (*destructor)(void*), void const* object, void* object_symbol) noexcept;

core::Result<os::Reservation, os::Errno>
__wrap__ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    core::ByteCount bytes, os::ReserveAlignment alignment) noexcept;
core::Result<os::Reservation, os::Errno>
__wrap__ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentENS1_2IdINS0_13ReserveCapTagEmEE(
    core::ByteCount bytes, os::ReserveAlignment alignment, os::ReserveCap cap) noexcept;
core::Result<os::Reservation, os::Errno>
__wrap__ZN10foundation2os15reserve_countedENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    core::ByteCount bytes, os::ReserveAlignment alignment) noexcept;
core::Result<os::Reservation, os::Errno>
__wrap__ZN10foundation2os18reserve_read_writeENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    core::ByteCount bytes, os::ReserveAlignment alignment) noexcept;
core::Result<os::CommittedRange, os::Errno>
__wrap__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(os::Reservation* self,
                                                                     os::ReservedRange const& range) noexcept;
core::Result<core::Unit, os::Errno> __wrap__ZN10foundation2os11Reservation19advise_wipe_on_forkERKNS0_13ReservedRangeE(
    os::Reservation* self, os::ReservedRange const& range) noexcept;
int __wrap___cxa_thread_atexit_impl(void (*destructor)(void*), void const* object, void* object_symbol) noexcept;

core::Result<os::Reservation, os::Errno>
__wrap__ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    core::ByteCount bytes, os::ReserveAlignment alignment) noexcept {
    return answer(range_request(bytes, alignment), os::Errno::enomem, [bytes, alignment] noexcept {
        return __real__ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(bytes,
                                                                                                             alignment);
    });
}
core::Result<os::Reservation, os::Errno>
__wrap__ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentENS1_2IdINS0_13ReserveCapTagEmEE(
    core::ByteCount bytes, os::ReserveAlignment alignment, os::ReserveCap cap) noexcept {
    return answer(ladder_request(), os::Errno::enomem, [bytes, alignment, cap] noexcept {
        return __real__ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentENS1_2IdINS0_13ReserveCapTagEmEE(
            bytes, alignment, cap);
    });
}
core::Result<os::Reservation, os::Errno>
__wrap__ZN10foundation2os15reserve_countedENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    core::ByteCount bytes, os::ReserveAlignment alignment) noexcept {
    return answer(range_request(bytes, alignment), os::Errno::enomem, [bytes, alignment] noexcept {
        return __real__ZN10foundation2os15reserve_countedENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
            bytes, alignment);
    });
}
core::Result<os::Reservation, os::Errno>
__wrap__ZN10foundation2os18reserve_read_writeENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    core::ByteCount bytes, os::ReserveAlignment alignment) noexcept {
    return answer(read_write_request(bytes), os::Errno::enomem, [bytes, alignment] noexcept {
        return note_writable(
            __real__ZN10foundation2os18reserve_read_writeENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
                bytes, alignment));
    });
}
core::Result<os::CommittedRange, os::Errno>
__wrap__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(os::Reservation* self,
                                                                     os::ReservedRange const& range) noexcept {
    return answer(commit_request(*self, range), os::Errno::enomem, [self, &range] noexcept {
        return __real__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(self, range);
    });
}
core::Result<core::Unit, os::Errno> __wrap__ZN10foundation2os11Reservation19advise_wipe_on_forkERKNS0_13ReservedRangeE(
    os::Reservation* self, os::ReservedRange const& range) noexcept {
    return answer(kWipeOnFork, os::Errno::einval, [self, &range] noexcept {
        return __real__ZN10foundation2os11Reservation19advise_wipe_on_forkERKNS0_13ReservedRangeE(self, range);
    });
}
int __wrap___cxa_thread_atexit_impl(void (*destructor)(void*), void const* object, void* object_symbol) noexcept {
    return answer_hook([destructor, object, object_symbol] noexcept {
        return __real___cxa_thread_atexit_impl(destructor, object, object_symbol);
    });
}
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

constexpr std::size_t kUnitBytes = core::kHugePageBytes.raw();
constexpr std::size_t kGiB = std::size_t{1} << 30;
constexpr std::size_t kSlotBytes = 4096;
constexpr std::size_t kSpanBytes = 3 * kUnitBytes;
constexpr std::uint8_t kStamp = 0xA5;

using Bytes = ::foundation::AlignedBytes<64>;
using Taken = core::Result<Bytes, alloc::AllocError>;

[[nodiscard]] core::Alloc alloc_of_test() noexcept { return ::foundation::effects::testing::test().alloc; }

template <std::size_t Count>
[[nodiscard]] Taken try_take() noexcept {
    return ::foundation::try_mint_aligned_bytes_zeroed(alloc_of_test(), alloc::BlockBytes<64>::constant<Count>());
}

template <std::size_t Count>
void take_or_end() noexcept {
    static_cast<void>(
        ::foundation::mint_aligned_bytes_zeroed(alloc_of_test(), alloc::BlockBytes<64>::constant<Count>()));
}

// Writes the first and the last byte of a block.
void write_ends(Bytes& block) noexcept {
    *block.view().get(0).expect("the first byte") = kStamp;
    *block.view().get(block.size() - 1).expect("the last byte") = kStamp;
}

template <class Body>
[[nodiscard]] fp::ChildReport run_child(TestRunnerCtx const& test, Body body) {
    fp::Child child = fp::spawn_child(test, std::move(body)).expect("the test starts a child");
    return fp::wait(std::move(child)).expect("the test waits for its child");
}

// A part of the allocator that the host can refuse: words of its text, and the
// error that a door that can fail gives for it.
struct RefusedPart final {
    core::TextView words{};
    alloc::AllocError error = alloc::AllocError::out_of_memory;
};

// The parts of the first take of a slot, in the order of the take.  The fork
// handlers are no part here: the span cache registers them at the start of
// the program, before the first take (fill_process_spans_at_start_).
constexpr core::FixedArray<RefusedPart, 9> kPartsOfSlot{
    RefusedPart{core::TextView{"refused each size of the window"}, alloc::AllocError::root_refused},
    RefusedPart{core::TextView{"no address space for the heap table"}, alloc::AllocError::root_refused},
    RefusedPart{core::TextView{"no address space for the registry of the spans"}, alloc::AllocError::root_refused},
    RefusedPart{core::TextView{"no address space for the envelope table"}, alloc::AllocError::root_refused},
    RefusedPart{core::TextView{"refused the page of the fork canary"}, alloc::AllocError::root_refused},
    RefusedPart{core::TextView{"refused the hook that ends the heap of a thread"}, alloc::AllocError::out_of_memory},
    RefusedPart{core::TextView{"refused the memory of the state of one more heap"}, alloc::AllocError::out_of_memory},
    RefusedPart{core::TextView{"refused the memory of a chunk of the allocator"}, alloc::AllocError::out_of_memory},
    RefusedPart{core::TextView{"refused the memory of the records of a chunk"}, alloc::AllocError::out_of_memory}};

// The parts of the first take of a span.  A span needs no heap.
constexpr core::FixedArray<RefusedPart, 7> kPartsOfSpan{
    RefusedPart{core::TextView{"refused each size of the window"}, alloc::AllocError::root_refused},
    RefusedPart{core::TextView{"no address space for the heap table"}, alloc::AllocError::root_refused},
    RefusedPart{core::TextView{"no address space for the registry of the spans"}, alloc::AllocError::root_refused},
    RefusedPart{core::TextView{"no address space for the envelope table"}, alloc::AllocError::root_refused},
    RefusedPart{core::TextView{"refused the page of the fork canary"}, alloc::AllocError::root_refused},
    RefusedPart{core::TextView{"gave no memory for a block of more than 2 MiB"}, alloc::AllocError::out_of_memory},
    RefusedPart{core::TextView{"no address space for the table of "}, alloc::AllocError::span_table_refused}};

constexpr core::TextView kGotItsBlock{"the first take got its block"};

// The words of the plain door for the two requests of the test.
constexpr core::TextView kSlotRequest{"the allocator gave no storage for 4096 bytes at the alignment 64: "};
constexpr core::TextView kSpanRequest{"the allocator gave no storage for 6291456 bytes at the alignment 64: "};

// The rows of the table of the fork hooks that owners took.
[[nodiscard]] std::uint32_t fork_hook_rows() noexcept { return os::detail::fork_door.rows_taken.load_acquire(); }

// In a child with an empty root: a take while the host refuses count requests
// from first on, and a second take with the plant gone.  The child writes the
// error of the first take, or that it got its block.  The second take gets its
// block, and the parts of the allocator are the ones of a process with no
// refusal.
template <std::size_t Count>
void take_with_plant(TestRunnerCtx const& test, std::uint32_t first, std::uint32_t count) {
    CRUCIBLE_TEST_ASSERT(test, !alloc::alloc_root_.is_ready());
    std::uint32_t const rows = fork_hook_rows();
    plant_refusals(first, count);
    Taken taken = try_take<Count>();
    remove_plant();
    if (taken.is_ok()) {
        core::report(core::Sink::Err, "{}\n", kGotItsBlock);
    } else {
        core::report(core::Sink::Err, "the first take got the error {}\n",
                     core::enum_name_text(taken.err().expect("the test above found an error")));
    }
    Bytes again = try_take<Count>().expect("with the plant gone, the host gives the block");
    write_ends(again);
    CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.is_ready() && fork_hook_rows() == rows + 1);
    if constexpr (Count <= kUnitBytes) {
        alloc::HeapCensus const census = alloc::current_heap().census();
        CRUCIBLE_TEST_ASSERT(test, census.chunks().raw() == 1 && census.slabs().raw() == 1);
        CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.claimed_heaps() == 1 && alloc::alloc_root_.live_heaps() == 1);
    } else {
        CRUCIBLE_TEST_ASSERT(test, alloc::process_span_counts().built_records == (taken.is_ok() ? 2U : 1U));
    }
}

[[nodiscard]] bool has_text(fp::ChildReport const& report, core::TextView text) noexcept {
    return core::find(report.output(), text).is_some();
}

// True when the text gives a remedy to its last word, so no remedy is cut at
// the capacity of the text.
[[nodiscard]] bool has_remedy(fp::ChildReport const& report) noexcept {
    return has_text(report, core::TextView{", and start it again"})
        || has_text(report, core::TextView{", or lower the memory of the process"})
        || has_text(report, core::TextView{"The allocator needs Linux 4.14 or a later version"});
}

// The most requests of one first take that the test accepts.
constexpr std::uint32_t kMostRequests = 64;

// Refuses one request of the first take, each time that the process makes it,
// for each request of the take in turn, until the take makes no request that
// the plant refuses.  The refused parts are the parts of the list, in its
// order.  Complexity: three children for each request.
template <std::size_t Count, std::size_t Parts>
void refuse_each_request(TestRunnerCtx const& test, core::FixedArray<RefusedPart, Parts> const& parts) {
    auto const part_at = [&parts](std::size_t index) noexcept -> RefusedPart {
        return parts.at(core::Index<Parts>::check(index).expect("the list of the test holds each refused part"));
    };
    std::size_t part = 0;
    std::uint32_t first = 0;
    for (;; ++first) {
        CRUCIBLE_TEST_ASSERT(test, first < kMostRequests);
        fp::ChildReport const failing =
            run_child(test, [&test, first] noexcept { take_with_plant<Count>(test, first, kSameRequest); });
        require_clean_exit(test, failing);
        if (has_text(failing, kGotItsBlock)) break;
        fp::ChildReport const ending = run_child(test, [first] noexcept {
            plant_refusals(first, kSameRequest);
            take_or_end<Count>();
        });
        // A request belongs to the part of the request before it, or to the
        // next part of the list.
        if (!has_text(ending, part_at(part).words)) ++part;
        if (!has_text(ending, part_at(part).words)) {
            core::report(core::Sink::Err, "the request {} belongs to no part of the list at its place: \"{}\"\n", first,
                         part_at(part).words);
        }
        require_death(test, ending, part_at(part).words);
        // The text starts with the bytes and the alignment of the request, and
        // ends with a remedy, whole.
        CRUCIBLE_TEST_ASSERT(test, has_text(ending, Count == kSlotBytes ? kSlotRequest : kSpanRequest));
        CRUCIBLE_TEST_ASSERT(test, has_remedy(ending));
        CRUCIBLE_TEST_ASSERT(test, has_text(failing, core::enum_name_text(part_at(part).error)));
        // The door asks a second time for the reason, and gets the block.
        fp::ChildReport const served =
            run_child(test, [&test, first] noexcept { take_with_plant<Count>(test, first, 1); });
        require_clean_exit(test, served);
        CRUCIBLE_TEST_ASSERT(test, has_text(served, kGotItsBlock));
    }
    CRUCIBLE_TEST_ASSERT(test, part + 1 == Parts);
}

void first_take_of_a_slot(TestRunnerCtx const& test) {
    refuse_each_request<kSlotBytes>(test, kPartsOfSlot);
    pass(test, "  first_take_of_a_slot: PASSED\n");
}

void first_take_of_a_span(TestRunnerCtx const& test) {
    refuse_each_request<kSpanBytes>(test, kPartsOfSpan);
    pass(test, "  first_take_of_a_span: PASSED\n");
}

// The address space of a root with the smallest window, up to each table.
constexpr std::size_t kWindowPart =
    kGiB + alloc::MetadataLayout::of(core::ElementCount{kGiB >> alloc::kChunkShift}).region_bytes().raw();
constexpr std::size_t kHeapTablePart = kWindowPart + alloc::kHeapTableSlotsBytes + 2 * alloc::kHeapTableGuardBytes;
constexpr std::size_t kRegistryPart = kHeapTablePart + alloc::kProcessSpanRecords * alloc::kSpanRecordBytes;

// A limit that holds the smallest root and its first blocks, and no window of
// 4 GiB.
constexpr core::ByteCount kRoomOfSmallestRoot{kGiB * 15 / 4};

// More address space than each take of the test asks for.
constexpr core::ByteCount kWideRoom{std::size_t{1} << 45};

// Under a limit with the room, the first take gives root_refused, and the
// plain take ends the process with the words of the part.  When the limit
// rises, the next take of the process gets its block.
void refuse_under_a_limit(TestRunnerCtx const& test, core::ByteCount room, core::TextView words) {
    fp::ChildReport const failing = run_child(test, [&test, room](fp::ForkedChild const& forked) noexcept {
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, room).is_ok());
        CRUCIBLE_TEST_ASSERT(test, try_take<kSlotBytes>().is_err_and([](alloc::AllocError error) noexcept {
            return error == alloc::AllocError::root_refused;
        }));
        CRUCIBLE_TEST_ASSERT(test, !alloc::alloc_root_.is_ready());
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kWideRoom).is_ok());
        Bytes again = try_take<kSlotBytes>().expect("the wide limit holds the root");
        write_ends(again);
        CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.is_ready());
    });
    require_clean_exit(test, failing);
    fp::ChildReport const ending = run_child(test, [&test, room](fp::ForkedChild const& forked) noexcept {
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, room).is_ok());
        take_or_end<kSlotBytes>();
    });
    require_death(test, ending, words);
}

void each_table_under_a_limit(TestRunnerCtx const& test) {
    refuse_under_a_limit(test, core::ByteCount{kGiB / 2}, core::TextView{"refused each size of the window"});
    refuse_under_a_limit(test, core::ByteCount{kWindowPart + alloc::kHeapTableSlotsBytes / 2},
                         core::TextView{"no address space for the heap table"});
    refuse_under_a_limit(test, core::ByteCount{kHeapTablePart + (kRegistryPart - kHeapTablePart) / 2},
                         core::TextView{"no address space for the registry of the spans"});
    refuse_under_a_limit(test, core::ByteCount{kRegistryPart + alloc::kEnvelopeTableBytes / 2},
                         core::TextView{"no address space for the envelope table"});
    pass(test, "  each_table_under_a_limit: PASSED\n");
}

// Under a limit with the room, the first take gets its block, and the host
// window has the bytes.
void expect_window(TestRunnerCtx const& test, core::ByteCount room, std::size_t window_bytes) {
    fp::ChildReport const report = run_child(test, [&test, room, window_bytes](fp::ForkedChild const& forked) noexcept {
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, room).is_ok());
        Bytes block = try_take<kSlotBytes>().expect("the room holds a root");
        write_ends(block);
        std::size_t const chunks = alloc::alloc_root_.window(alloc::kHostWindow).chunk_count();
        CRUCIBLE_TEST_ASSERT(test, chunks << alloc::kChunkShift == window_bytes);
    });
    require_clean_exit(test, report);
}

// The tables of the root.  A room with a window of 16 GiB and no place for the
// tables beside it, a room with both and no second range, and a room with the
// second range too.
constexpr std::size_t kTables = kRegistryPart - kWindowPart + alloc::kEnvelopeTableBytes;
constexpr std::size_t kRoomWithNoTables = 16 * kGiB + kTables / 2;
constexpr std::size_t kRoomWithNoSecondRange = 24 * kGiB + kTables;
constexpr std::size_t kRoomWithSecondRange = 34 * kGiB + kTables;

// The window is the largest one that leaves its tables their place and the
// process a second range of its size.  The smallest one needs no such range.
void window_leaves_room(TestRunnerCtx const& test) {
    expect_window(test, core::ByteCount{kRoomWithNoTables}, 4 * kGiB);
    expect_window(test, core::ByteCount{kRoomWithNoSecondRange}, 4 * kGiB);
    expect_window(test, core::ByteCount{kRoomWithSecondRange}, 16 * kGiB);
    expect_window(test, kRoomOfSmallestRoot, kGiB);
    pass(test, "  window_leaves_room: PASSED\n");
}

// The largest slot, which takes a whole chunk, and a small slot whose count in
// a chunk is no whole count of the blocks of a refill.
constexpr auto kChunkBlock = alloc::BlockBytes<4096>::constant<kUnitBytes>();
constexpr auto kSmallBlock = alloc::BlockBytes<16>::constant<112>();
constexpr alloc::SizeClass kSmallClass =
    alloc::class_for(alloc::Layout::of_bytes<112, 16>()).expect("the small block has a class");

// The chunks of a window of 1 GiB that a heap can own, and the small blocks of
// one chunk.
constexpr std::size_t kOwnableChunks = alloc::kChunksPerExtent - 1;
constexpr std::size_t kSmallBlocksOfChunk = std::size_t{alloc::slab_slots(kSmallClass)} * alloc::kUnitsPerChunk;

// Takes a block that nobody gives back, or gives the error of the refusal.  An
// Immortal ends no object, so the block ends with the process, a child of the
// test.
template <std::size_t Align>
[[nodiscard]] core::Option<alloc::AllocError> take_and_leak(alloc::BlockBytes<Align> bytes) noexcept {
    core::Result<::foundation::UnwrittenBytes<Align>, alloc::AllocError> taken =
        ::foundation::try_mint_aligned_bytes(alloc_of_test(), bytes);
    if (taken.is_err()) return std::move(taken).err();
    core::Immortal<::foundation::UnwrittenBytes<Align>> kept{};
    static_cast<void>(kept.fill(std::move(taken).expect("the test above found a block")));
    return core::none;
}

[[nodiscard]] bool is_window_full(core::Option<alloc::AllocError> const& refusal) noexcept {
    return refusal.is_some_and(
        [](alloc::AllocError error) noexcept { return error == alloc::AllocError::window_full; });
}

// Takes blocks until the allocator refuses one with window_full, and gives the
// count.
template <std::size_t Align>
[[nodiscard]] std::size_t leak_to_the_end(TestRunnerCtx const& test, alloc::BlockBytes<Align> bytes) noexcept {
    std::size_t count = 0;
    for (;;) {
        core::Option<alloc::AllocError> const refusal = take_and_leak(bytes);
        if (refusal.is_none()) {
            ++count;
            continue;
        }
        CRUCIBLE_TEST_ASSERT(test, is_window_full(refusal));
        return count;
    }
}

// Each chunk of the smallest window holds one block of 2 MiB.  The next take
// of each size gives window_full, and the plain take ends the process.  A
// release of one block serves the next take of its size.
void full_window(TestRunnerCtx const& test) {
    fp::ChildReport const failing = run_child(test, [&test](fp::ForkedChild const& forked) noexcept {
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kRoomOfSmallestRoot).is_ok());
        {
            [[maybe_unused]] ::foundation::UnwrittenBytes<4096> const held =
                ::foundation::mint_aligned_bytes(alloc_of_test(), kChunkBlock);
            CRUCIBLE_TEST_ASSERT(test, 1 + leak_to_the_end(test, kChunkBlock) == kOwnableChunks);
            CRUCIBLE_TEST_ASSERT(test, is_window_full(take_and_leak(kSmallBlock))
                                           && is_window_full(take_and_leak(kChunkBlock)));
        }
        CRUCIBLE_TEST_ASSERT(test, take_and_leak(kChunkBlock).is_none());
        CRUCIBLE_TEST_ASSERT(test, is_window_full(take_and_leak(kChunkBlock)));
    });
    require_clean_exit(test, failing);
    fp::ChildReport const ending = run_child(test, [&test](fp::ForkedChild const& forked) noexcept {
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kRoomOfSmallestRoot).is_ok());
        static_cast<void>(leak_to_the_end(test, kChunkBlock));
        static_cast<void>(::foundation::mint_aligned_bytes(alloc_of_test(), kChunkBlock));
    });
    require_death(test, ending, core::TextView{"holds no free chunk: a claim took each of its 512 chunks"});
    pass(test, "  full_window: PASSED\n");
}

// One chunk of the window is left, and the small blocks take it.  The last
// refill of the chunk gets fewer blocks than it asks for, and the takes give
// each of them: the count is the count of the slots of the chunk.
void last_chunk_ends_inside_a_refill(TestRunnerCtx const& test) {
    constexpr std::size_t refill = alloc::bin_capacity(kSmallClass) / 2;
    static_assert(kSmallBlocksOfChunk % refill != 0);
    fp::ChildReport const report = run_child(test, [&test](fp::ForkedChild const& forked) noexcept {
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kRoomOfSmallestRoot).is_ok());
        for (std::size_t chunk = 0; chunk + 1 < kOwnableChunks; ++chunk) {
            CRUCIBLE_TEST_ASSERT(test, take_and_leak(kChunkBlock).is_none());
        }
        {
            [[maybe_unused]] ::foundation::UnwrittenBytes<16> const held =
                ::foundation::mint_aligned_bytes(alloc_of_test(), kSmallBlock);
            CRUCIBLE_TEST_ASSERT(test, 1 + leak_to_the_end(test, kSmallBlock) == kSmallBlocksOfChunk);
        }
        CRUCIBLE_TEST_ASSERT(test, take_and_leak(kSmallBlock).is_none());
        CRUCIBLE_TEST_ASSERT(test, is_window_full(take_and_leak(kSmallBlock)));
        CRUCIBLE_TEST_ASSERT(test, alloc::current_heap().census().chunks().raw() == kOwnableChunks);
    });
    require_clean_exit(test, report);
    pass(test, "  last_chunk_ends_inside_a_refill: PASSED\n");
}

// On a thread with no heap, while the heap table reads full: the take gives
// heap_table_full, and it leaves the thread with no heap.  With the table
// restored, the next take claims a heap.
[[nodiscard]] bool take_with_a_full_heap_table() noexcept {
    ::foundation::effects::Test const test = ::foundation::effects::testing::test();
    bool const had_no_heap = alloc::is_sentinel(alloc::current_heap());
    std::uint32_t const claimed = ::foundation::heap::RootTesting::fill_heap_table(test);
    bool const is_refused = try_take<kSlotBytes>().is_err_and(
        [](alloc::AllocError error) noexcept { return error == alloc::AllocError::heap_table_full; });
    bool const has_no_heap = alloc::is_sentinel(alloc::current_heap());
    ::foundation::heap::RootTesting::restore_heap_table(test, claimed);
    Taken again = try_take<kSlotBytes>();
    return had_no_heap && is_refused && has_no_heap && again.is_ok() && !alloc::is_sentinel(alloc::current_heap());
}

void full_heap_table(TestRunnerCtx const& test) {
    fp::ChildReport const failing = run_child(test, [&test] noexcept {
        alloc::ensure_root();
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                                return take_with_a_full_heap_table();
                            }).expect("the host starts the thread of the test");
        CRUCIBLE_TEST_ASSERT(test, values.at(::fixy::index<0>()));
    });
    require_clean_exit(test, failing);
    expect_dies(
        test,
        [] noexcept {
            alloc::ensure_root();
            static_cast<void>(::foundation::heap::RootTesting::fill_heap_table(::foundation::effects::testing::test()));
            take_or_end<kSlotBytes>();
        },
        core::TextView{"the heap table of the allocator holds 65534 heaps, and a live thread holds each one"});
    pass(test, "  full_heap_table: PASSED\n");
}

// The threads of the shared start: the ones at the plant, the ones that found
// an empty root there, and the takes of them that the host refused.
constinit core::Atomic<std::uint32_t> threads_at_the_plant{0};
constinit core::Atomic<std::uint32_t> threads_with_empty_root{0};
constinit core::Atomic<std::uint32_t> refused_takes{0};
constinit core::Atomic<std::uint32_t> is_plant_set{0};
constexpr std::uint32_t kStarters = 8;

// Waits for each other thread, and then takes a slot until it gets one.  The
// last thread at the plant sets it.  The plant refuses each request, so no
// take gets a slot before the refused take number kStarters removes it.  So
// the count of the refused takes needs no order of the threads and no count
// of the requests of a start.
void start_a_shared_root() noexcept {
    if (!alloc::alloc_root_.is_ready()) static_cast<void>(threads_with_empty_root.fetch_add_acq_rel(1));
    if (threads_at_the_plant.fetch_add_acq_rel(1) + 1 == kStarters) {
        plant_refusals(0, kEachRequest);
        is_plant_set.store_release(1);
    }
    while (is_plant_set.load_acquire() == 0) {
        CRUCIBLE_SPIN_PAUSE;
    }
    while (try_take<kSlotBytes>().is_err()) {
        if (refused_takes.fetch_add_acq_rel(1) + 1 == kStarters) remove_plant();
    }
}

void threads_share_a_refused_start(TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [&test] noexcept {
        auto const starter = [] noexcept { return [] noexcept { start_a_shared_root(); }; };
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, starter(), starter(), starter(), starter(),
                                   starter(), starter(), starter(), starter())
            .expect("the host starts the threads of the test");
        CRUCIBLE_TEST_ASSERT(test, threads_with_empty_root.load_acquire() == kStarters);
        CRUCIBLE_TEST_ASSERT(test, refused_takes.load_acquire() >= kStarters && refusals_left.load_acquire() == 0);
        CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.is_ready());
        CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.claimed_heaps() <= kStarters);
    });
    require_clean_exit(test, report);
    pass(test, "  threads_share_a_refused_start: PASSED\n");
}

}  // namespace

// True when the test runs under qemu-user (test/foundation/CMakeLists.txt sets
// the definition).  qemu-user takes a limit of the address space and ignores
// it, so no request of a limited child fails there.
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    // The mint of an owner takes an identity, whose first take on a thread
    // claims the slot of the thread and registers a fork hook of the slots.
    // The claim here gives each child that row, so a child counts only the
    // rows of the allocator.
    static_cast<void>(::foundation::current_thread_slot());
    first_take_of_a_slot(test);
    first_take_of_a_span(test);
    if (kIsUnderEmulator) {
        core::report(core::Sink::Err,
                     "each_table_under_a_limit, window_leaves_room, full_window, last_chunk_ends_inside_a_refill: "
                     "SKIPPED (qemu-user ignores a limit of the address space, so the window has its full size)\n");
    } else {
        each_table_under_a_limit(test);
        window_leaves_room(test);
        full_window(test);
        last_chunk_ends_inside_a_refill(test);
    }
    full_heap_table(test);
    threads_share_a_refused_start(test);
    pass(test, "test_alloc_take_refusals: PASSED\n");
    return 0;
}
