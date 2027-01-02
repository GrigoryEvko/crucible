// The refused takes of the allocator of the base (foundation/alloc/TakeRefusal.h)
// at the owners of the base.
//
// This binary links the arm of src/foundation/os/Heap.cpp that takes each
// block from the allocator of the base (cmake/HeapDoor.cmake).  The target also
// links with the linker option --wrap for each door through which a take asks
// the host: the reserves, the commits and the advice of the page source, and
// the value of the thread key of the exit hooks.  A plant in the wrappers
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
//   - A window that foreign code fills with blocks that go back by their address.  The last quarter stays for the
//     program itself.
//   - A heap table with no free heap, on a thread with no heap: the take gives its error, and
//     the release of a block of another thread brings the block home.
//   - Eight threads start one root while the host refuses each request.  The
//     eighth refused take ends the refusals in the middle of the starts of the
//     other threads, and each thread gets its block in the end.
//
// The refusals of the spans (foundation/alloc/Spans.h) also go through three more
// wrappers: Reservation::try_unmap, which a case refuses or holds, the clock
// monotonic_nanoseconds, which only the case moves, and sleep_for, which counts each
// sleep.  So no case depends on the time that the host gives a thread.  Each sleep goes
// to the kernel, and a sleep that the kernel refuses ends the process.
//   - A refused unmap leaves each free span on its stack, with its entry of the
//     unit table and its poison, and the take gives its error.  A filter of the
//     system calls refuses it, so the unmap of a sanitizer runs up to the kernel.
//   - A take that unmaps free spans gets a span that another thread gives in that
//     time, and it unmaps no more of them.
//   - A try of the kept spans hides one of them at a time, so a take of another thread gets one of
//     the others.
//   - A step of the purge beside a take that has the turn holds one span at a time, so the
//     take finds each of the others.
//   - Two refused takes that both fit are both served, because the second one waits
//     for the turn while the first one holds a span that it unmaps.  The wait is a
//     spin up to kRefusalTurnSpin of the clock, and then it sleeps.
//   - A thread that stops while it has the turn delays another take for exactly
//     kRefusalTurnWait of the clock.  That take then goes on without the turn.
//   - A take that waits for the turn gets a span that another thread gives in that time.
//   - The second request of a caller waits for no turn, and a request of more bytes than
//     the host has waits for none.
//   - A child of a fork takes the turn of a thread of its parent with no wait.
//   - A take ends after one unmap for each record, also when each unmap is
//     followed by a give of another span that takes the room again.
//   - Four threads take and end small spans while two threads take large ones, whose
//     reserves the wrapper refuses three times of four.  So the refused takes unmap
//     the small spans while the other threads pop and push them.
//   - A zeroed request that asks a second time after a refusal, and then gets a
//     written span, reads zero.
//
// A flip of the purge of the spans stands still between its two exchanges
// (RootTesting::with_open_flip), so the one free span of the case is on no stack.
//   - A take waits for the end of the flip, and it gets that span.
//   - A take waits for exactly kSpanFlipWait of the clock when the flip does not end.
//     Then it maps a fresh span.
//   - A child of a fork does not wait for the flip of its parent.
//   - A take whose span is on the older stack does not wait.
//
// The wrapper of decommit_each holds the decommit of the spans or of the chunks of a step, or loses
// a half of the one of a span.
//   - Three takes while the purger has the three free spans of a step in its hand get fresh
//     spans, and the decommit changes no byte of them.
//   - After an error of the kernel in the middle of a decommit, each byte of the span counts
//     as old, also when an earlier step gave a part of it back.
//   - A take of a chunk passes over the chunks of a step that stands still, and it does not
//     wait when the stack holds no other chunk.  The chunks keep their order.
//   - A child of a fork takes the chunks of a step that stands still in its parent.
//   - Eight threads that take beside a purger with no rest claim a bounded count of fresh
//     chunks.
//
// ThreadSanitizer unmaps a part of its shadow in an unmap and then maps it again.
// Under a limit of the address space, a mapping of another thread between the two
// steps ends the process.  So no case with a limit lets two threads map or unmap at the
// same time.

#include <foundation/AlignedBytes.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/ThreadSlot.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/Spans.h>
#include <foundation/alloc/Window.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Id.h>
#include <foundation/core/Immortal.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/LargeTesting.h>
#include <foundation/heap/RootTesting.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>
#include <foundation/os/ThreadExit.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/ChunkSourceTesting.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>

#include "../filtered_call.h"
#include "../test_part.h"
#include "filled_run.h"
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

// The answer to the value of a thread key.  The C library gives ENOMEM, 12, when it
// has no memory for the value of a key above the first 32.
template <class Ask>
[[nodiscard]] int answer_hook(Ask ask) noexcept {
    return is_refused_by_plant(kThreadExitHook) ? 12 : ask();
}

constexpr std::size_t kMiB = std::size_t{1} << 20;

// A span of bytes for node 0, which each host has.
[[nodiscard]] alloc::SpanRequest on_node_zero(std::size_t bytes) noexcept {
    return alloc::SpanRequest{core::ByteCount{bytes}, os::Placement::on_node(os::NumaNodeId::constant<0>())};
}

void wait_for(core::Atomic<std::uint32_t> const& word) noexcept {
    while (word.load_acquire() == 0)
        CRUCIBLE_SPIN_PAUSE;
}

// What the wrapper of Reservation::try_unmap does.
enum class UnmapPlan : std::uint8_t {
    // Asks the kernel.
    kernel,
    // Asks the kernel unmaps_left times.  From then on, the kernel refuses each unmap of
    // refused_bytes by this thread, as it does at vm.max_map_count.
    refuse,
    // Stops its thread before the next unmap until the case releases it, and then follows kernel.
    hold,
    // Asks the kernel, and then takes and gives a span of 2 MiB, which takes the room again.
    refill,
    // Asks the kernel.  After unmaps_left more unmaps, it takes the gift of another thread before it
    // returns, and then follows kernel.
    gift,
};
constinit core::Atomic<UnmapPlan> unmap_plan{UnmapPlan::kernel};
constinit core::Atomic<std::uint32_t> unmaps_left{0};
constinit core::Atomic<std::uint32_t> refused_bytes{0};
constinit core::Atomic<std::uint32_t> is_holder_stopped{0};
constinit core::Atomic<std::uint32_t> is_holder_released{0};

// The exit code of a child on a host that refuses a filter of its system calls.
constexpr std::uint8_t kNoFilter = 4;

// Puts the filter of the plan refuse in front of the unmaps of this thread.  The unmap of a sanitizer
// still runs up to the kernel, so it clears the poison of the range as at a real refusal.
void refuse_unmaps_from_now() noexcept {
    bool const is_filtered = ::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::munmap,
                                                            .argument = ::crucible::test::CallArgument::second,
                                                            .value = refused_bytes.load_acquire(),
                                                            .error = core::some(os::Errno::enomem)});
    if (!is_filtered) fp::exit_now(TestRunnerCtx{::foundation::effects::testing::test()}, kNoFilter);
    unmap_plan.store_release(UnmapPlan::kernel);
}

// The threads of a case that reached their start.
constinit core::Atomic<std::uint32_t> takers_ready{0};

// The gift of another thread: the words that ask for it and that tell its end.
constinit core::Atomic<std::uint32_t> is_gift_due{0};
constinit core::Atomic<std::uint32_t> is_gift_given{0};

void take_gift() noexcept {
    is_gift_due.store_release(1);
    wait_for(is_gift_given);
}

template <class Ask>
[[nodiscard]] core::Result<core::Unit, os::Errno> answer_unmap(Ask ask) noexcept {
    UnmapPlan const plan = unmap_plan.load_acquire();
    if (plan == UnmapPlan::refuse) {
        std::uint32_t const left = unmaps_left.load_acquire();
        if (left == 0) {
            refuse_unmaps_from_now();
        } else {
            unmaps_left.store_release(left - 1);
        }
    }
    if (plan == UnmapPlan::hold) {
        unmap_plan.store_release(UnmapPlan::kernel);
        is_holder_stopped.store_release(1);
        wait_for(is_holder_released);
    }
    core::Result<core::Unit, os::Errno> unmapped = ask();
    if (plan == UnmapPlan::refill) {
        static_cast<void>(alloc::mint_node_span(::foundation::effects::testing::test().alloc, on_node_zero(2 * kMiB))
                              .expect("the room of the case holds a span of 2 MiB"));
    }
    if (plan == UnmapPlan::gift) {
        std::uint32_t const left = unmaps_left.load_acquire();
        if (left != 0) {
            unmaps_left.store_release(left - 1);
        } else {
            unmap_plan.store_release(UnmapPlan::kernel);
            take_gift();
        }
    }
    return unmapped;
}

// The stack that a case flips: the spans of 4 MiB of node 0.
constexpr std::size_t kFlippedBytes = 4 * kMiB;

// The bytes of the chunks that one full step of the purge gives back in one run.
constexpr std::size_t kChunkStepBytes = alloc::kChunkPurgeBytesPerStep.raw();

// What the wrapper of decommit_each does with the next list of ranges that hold planned_bytes
// together.  Each other list goes to the kernel.
enum class DecommitPlan : std::uint8_t {
    // Asks the kernel.
    kernel,
    // Stops its thread before the decommit until the case releases it, and then follows kernel.
    hold,
    // Gives the first half of the one range back and then a refusal, as the kernel does when an
    // error comes in the middle.  Then it follows kernel.
    lose_half,
};
constinit core::Atomic<DecommitPlan> decommit_plan{DecommitPlan::kernel};
constinit core::Atomic<std::size_t> planned_bytes{0};

void plan_decommit(DecommitPlan plan, std::size_t bytes) noexcept {
    planned_bytes.store_release(bytes);
    decommit_plan.store_release(plan);
}

constinit core::Atomic<std::uint32_t> is_purger_stopped{0};
constinit core::Atomic<std::uint32_t> is_purger_released{0};

void stop_until_released() noexcept {
    is_purger_stopped.store_release(1);
    wait_for(is_purger_released);
}

template <class Ask>
[[nodiscard]] os::DecommitRangeSet answer_decommit(os::DecommitRanges const& ranges, os::DecommitOwners const& owners,
                                                   Ask ask) noexcept {
    std::size_t bytes = 0;
    for (os::CommittedRange const& range : ranges)
        bytes += range.size().raw();
    DecommitPlan const plan = decommit_plan.load_acquire();
    if (plan == DecommitPlan::kernel || bytes != planned_bytes.load_acquire()) return ask(ranges);
    decommit_plan.store_release(DecommitPlan::kernel);
    if (plan == DecommitPlan::hold) {
        stop_until_released();
        return ask(ranges);
    }
    CRUCIBLE_FATAL_INVARIANT(ranges.size() == 1);
    os::CommittedRange const range = *ranges.get(0).expect("the one range of the list");
    os::DecommitRanges half{};
    auto cut = [&range, &half, bytes](os::Reservation& owner) noexcept {
        static_cast<void>(
            half.append(owner.part_of(range, range.start(), core::ByteCount{bytes / 2}).expect("half of the range"))
                .expect("an empty list has room for a range"));
    };
    owners(0, os::DecommitUse{cut});
    static_cast<void>(ask(half));
    os::DecommitRangeSet refused{};
    refused.set(core::index<0>());
    return refused;
}

// The large span of a case, and the counted reserves of its bytes since the case started them.  Of
// each four, the wrapper refuses the first three.  No other reserve of the case has these bytes.
constexpr std::size_t kLargeSpanBytes = 60 * kMiB;
constinit core::Atomic<std::uint32_t> is_large_counted{0};
constinit core::Atomic<std::uint32_t> large_reserves{0};

[[nodiscard]] bool is_refused_as_large(core::ByteCount bytes) noexcept {
    if (is_large_counted.load_acquire() == 0 || bytes.raw() != kLargeSpanBytes) return false;
    return large_reserves.fetch_add_acq_rel(1) % 4 != 3;
}

// The number of the counted reserve in which a case gets the gift of another thread, from 1 on, or
// zero for no gift.
constinit core::Atomic<std::uint32_t> gift_reserve{0};

// The answer to a reserve whose bytes the kernel counts, which is the reserve of a span.
template <class Ask>
[[nodiscard]] auto answer_counted(core::ByteCount bytes, os::ReserveAlignment alignment, Ask ask) noexcept
    -> decltype(ask()) {
    if (gift_reserve.load_acquire() != 0 && gift_reserve.fetch_sub_acq_rel(1) == 1) take_gift();
    if (is_refused_as_large(bytes)) return core::err(os::Errno::enomem);
    return answer(range_request(bytes, alignment), os::Errno::enomem, ask);
}

// The clock of a case, which each read moves by clock_step.  Zero gives the clock of the host.
constinit core::Atomic<std::uint64_t> stated_clock{0};
constinit core::Atomic<std::uint64_t> clock_step{0};
constinit core::Atomic<std::uint32_t> clock_reads{0};
constexpr std::uint64_t kStartOfClock = 1;

template <class Ask>
[[nodiscard]] os::MonotonicStamp answer_clock(Ask ask) noexcept {
    if (stated_clock.load_acquire() == 0) return ask();
    std::uint64_t const now = stated_clock.fetch_add_acq_rel(clock_step.load_acquire());
    static_cast<void>(clock_reads.fetch_add_acq_rel(1));
    return os::MonotonicStamp{now};
}

// The sleeps of a case.  A refused take ignores the answer of the kernel.  So a sleep that the kernel
// refuses would be a spin that no count shows, and the wrapper ends the process for it.
constinit core::Atomic<std::uint32_t> clock_sleeps{0};

template <class Ask>
[[nodiscard]] core::Result<core::Unit, os::Errno> answer_sleep(Ask ask) noexcept {
    static_cast<void>(clock_sleeps.fetch_add_acq_rel(1));
    core::Result<core::Unit, os::Errno> const slept = ask();
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    CRUCIBLE_TEST_ASSERT(test, slept.is_ok() || slept.err() == core::some(os::Errno::eintr));
    return slept;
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
__real__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(os::Reservation& self,
                                                                     os::ReservedRange const& range) noexcept;
core::Result<core::Unit, os::Errno> __real__ZN10foundation2os11Reservation19advise_wipe_on_forkERKNS0_13ReservedRangeE(
    os::Reservation& self, os::ReservedRange const& range) noexcept;
int __real_pthread_setspecific(unsigned int key, std::uintptr_t value) noexcept;
core::Result<core::Unit, os::Errno> __real__ZN10foundation2os11Reservation9try_unmapEv(os::Reservation& self) noexcept;
os::DecommitRangeSet
__real__ZN10foundation2os13decommit_eachERKNS_4core9FixedListINS0_14CommittedRangeELm64EEERKNS1_7CallRefIDoFvmRKNS7_IDoFvRNS0_11ReservationEEEEEEE(
    os::DecommitRanges const& ranges, os::DecommitOwners const& owners) noexcept;
os::MonotonicStamp __real__ZN10foundation2os21monotonic_nanosecondsEv() noexcept;
core::Result<core::Unit, os::Errno>
__real__ZN10foundation2os9sleep_forENS0_15RefusalSleepKeyENS_4core8QuantityINS2_4unit10NanosecondEmEE(
    os::RefusalSleepKey key, os::Nanoseconds duration) noexcept;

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
__wrap__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(os::Reservation& self,
                                                                     os::ReservedRange const& range) noexcept;
core::Result<core::Unit, os::Errno> __wrap__ZN10foundation2os11Reservation19advise_wipe_on_forkERKNS0_13ReservedRangeE(
    os::Reservation& self, os::ReservedRange const& range) noexcept;
int __wrap_pthread_setspecific(unsigned int key, std::uintptr_t value) noexcept;
core::Result<core::Unit, os::Errno> __wrap__ZN10foundation2os11Reservation9try_unmapEv(os::Reservation& self) noexcept;
os::DecommitRangeSet
__wrap__ZN10foundation2os13decommit_eachERKNS_4core9FixedListINS0_14CommittedRangeELm64EEERKNS1_7CallRefIDoFvmRKNS7_IDoFvRNS0_11ReservationEEEEEEE(
    os::DecommitRanges const& ranges, os::DecommitOwners const& owners) noexcept;
os::MonotonicStamp __wrap__ZN10foundation2os21monotonic_nanosecondsEv() noexcept;
core::Result<core::Unit, os::Errno>
__wrap__ZN10foundation2os9sleep_forENS0_15RefusalSleepKeyENS_4core8QuantityINS2_4unit10NanosecondEmEE(
    os::RefusalSleepKey key, os::Nanoseconds duration) noexcept;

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
    return answer_counted(bytes, alignment, [bytes, alignment] noexcept {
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
__wrap__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(os::Reservation& self,
                                                                     os::ReservedRange const& range) noexcept {
    return answer(commit_request(self, range), os::Errno::enomem, [&self, &range] noexcept {
        return __real__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(self, range);
    });
}
core::Result<core::Unit, os::Errno> __wrap__ZN10foundation2os11Reservation19advise_wipe_on_forkERKNS0_13ReservedRangeE(
    os::Reservation& self, os::ReservedRange const& range) noexcept {
    return answer(kWipeOnFork, os::Errno::einval, [&self, &range] noexcept {
        return __real__ZN10foundation2os11Reservation19advise_wipe_on_forkERKNS0_13ReservedRangeE(self, range);
    });
}
int __wrap_pthread_setspecific(unsigned int key, std::uintptr_t value) noexcept {
    return answer_hook([key, value] noexcept { return __real_pthread_setspecific(key, value); });
}
core::Result<core::Unit, os::Errno> __wrap__ZN10foundation2os11Reservation9try_unmapEv(os::Reservation& self) noexcept {
    return answer_unmap([&self] noexcept { return __real__ZN10foundation2os11Reservation9try_unmapEv(self); });
}
os::DecommitRangeSet
__wrap__ZN10foundation2os13decommit_eachERKNS_4core9FixedListINS0_14CommittedRangeELm64EEERKNS1_7CallRefIDoFvmRKNS7_IDoFvRNS0_11ReservationEEEEEEE(
    os::DecommitRanges const& ranges, os::DecommitOwners const& owners) noexcept {
    return answer_decommit(ranges, owners, [&owners](os::DecommitRanges const& asked) noexcept {
        return __real__ZN10foundation2os13decommit_eachERKNS_4core9FixedListINS0_14CommittedRangeELm64EEERKNS1_7CallRefIDoFvmRKNS7_IDoFvRNS0_11ReservationEEEEEEE(
            asked, owners);
    });
}
os::MonotonicStamp __wrap__ZN10foundation2os21monotonic_nanosecondsEv() noexcept {
    return answer_clock([] noexcept { return __real__ZN10foundation2os21monotonic_nanosecondsEv(); });
}
core::Result<core::Unit, os::Errno>
__wrap__ZN10foundation2os9sleep_forENS0_15RefusalSleepKeyENS_4core8QuantityINS2_4unit10NanosecondEmEE(
    os::RefusalSleepKey key, os::Nanoseconds duration) noexcept {
    return answer_sleep([key, duration] noexcept {
        return __real__ZN10foundation2os9sleep_forENS0_15RefusalSleepKeyENS_4core8QuantityINS2_4unit10NanosecondEmEE(
            key, duration);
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
    RefusedPart{core::TextView{"no memory for the hook that ends the heap of a thread"},
                alloc::AllocError::out_of_memory},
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

// Makes the thread of a child one that registered no exit hook.  The first registration of a
// thread covers the later ones, and the thread of the test holds a thread slot before the fork.
void forget_registrations() noexcept { os::detail::thread_exit_bits = 0; }

// In a child with an empty root: a take while the host refuses count requests
// from first on, and a second take with the plant gone.  The child writes the
// error of the first take, or that it got its block.  The second take gets its
// block, and the parts of the allocator are the ones of a process with no
// refusal.
template <std::size_t Count>
void take_with_plant(TestRunnerCtx const& test, std::uint32_t first, std::uint32_t count) {
    CRUCIBLE_TEST_ASSERT(test, !alloc::alloc_root_.is_ready());
    std::uint32_t const rows = fork_hook_rows();
    forget_registrations();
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
            forget_registrations();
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

// Foreign code takes blocks by their address up to a refusal, and it leaves the last quarter of the window.  A block that
// goes back serves foreign code again, and the program itself gets each chunk of the last quarter.
void foreign_blocks_leave_a_quarter(TestRunnerCtx const& test) {
    using ::foundation::heap::RawHeap;
    fp::ChildReport const report = run_child(test, [&test](fp::ForkedChild const& forked) noexcept {
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kRoomOfSmallestRoot).is_ok());
        auto const take_foreign = [&test]() noexcept {
            return RawHeap::take_of_address(test.cap(), core::ByteCount{alloc::kLargestSlotBytes});
        };
        std::size_t blocks = 0;
        alloc::AddressWord last{0};
        for (alloc::AddressWord next = take_foreign(); next != alloc::AddressWord{0}; next = take_foreign()) {
            last = next;
            ++blocks;
        }
        CRUCIBLE_TEST_ASSERT(test, blocks == alloc::kChunksPerExtent / 4 * 3);
        RawHeap::release_address(test.cap(), last);
        CRUCIBLE_TEST_ASSERT(test, take_foreign() == last && take_foreign() == alloc::AddressWord{0});
        CRUCIBLE_TEST_ASSERT(test, take_and_leak(kSmallBlock).is_none());
        CRUCIBLE_TEST_ASSERT(test, 1 + leak_to_the_end(test, kChunkBlock) == kOwnableChunks - blocks);
    });
    require_clean_exit(test, report);
    pass(test, "  foreign_blocks_leave_a_quarter: PASSED\n");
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

// On a thread with no heap, while the heap table reads full: the release of a block of
// another thread.  True when the thread has no heap after it.
[[nodiscard]] bool release_with_a_full_heap_table(Bytes block) noexcept {
    ::foundation::effects::Test const test = ::foundation::effects::testing::test();
    std::uint32_t const claimed = ::foundation::heap::RootTesting::fill_heap_table(test);
    { [[maybe_unused]] Bytes const ended = std::move(block); }
    bool const has_no_heap = alloc::is_sentinel(alloc::current_heap());
    ::foundation::heap::RootTesting::restore_heap_table(test, claimed);
    return has_no_heap;
}

// The slots that the heap of the calling thread counts as taken, after it took back each
// block that came home.
[[nodiscard]] std::size_t taken_slots_of_caller() noexcept {
    alloc::HeapState& heap = alloc::current_heap();
    heap.flush_bins();
    return heap.census().taken_slots().raw();
}

void release_beside_a_full_heap_table(TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [&test] noexcept {
        Bytes block = try_take<kSlotBytes>().expect("the host gives the first block");
        CRUCIBLE_TEST_ASSERT(test, taken_slots_of_caller() == 1);
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{},
                                                       [owned = std::move(block)]() mutable noexcept {
                                                           return release_with_a_full_heap_table(std::move(owned));
                                                       })
                                .expect("the host starts the thread of the test");
        CRUCIBLE_TEST_ASSERT(test, values.at(::fixy::index<0>()));
        CRUCIBLE_TEST_ASSERT(test, taken_slots_of_caller() == 0);
    });
    require_clean_exit(test, report);
    pass(test, "  release_beside_a_full_heap_table: PASSED\n");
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
        core::TextView{"the heap table of the allocator holds 65532 heaps, and a live thread holds each one"});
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

// A room that no span fits.  A reserve of a span maps its bytes and, for a moment, one period of
// the places of spans less one page.
constexpr core::ByteCount kRoomOfNoSpan{16 * kMiB};
static_assert(kRoomOfNoSpan < os::kSpanPlacePeriod);
constexpr std::size_t kFreeSpans = 64;

using SpanTaken = core::Result<alloc::NodeSpan, alloc::AllocError>;

// A span whose pages go to the nodes of a set.  No stack holds such a span, so a refused take of
// one goes to the turn at once.
[[nodiscard]] SpanTaken take_interleaved(std::size_t bytes) noexcept {
    os::NumaNodeSet nodes{};
    nodes.set(os::NumaNodeId::constant<0>());
    return alloc::mint_node_span(alloc_of_test(),
                                 alloc::SpanRequest{core::ByteCount{bytes}, os::Placement::interleaved(nodes)});
}

// Puts count free spans of the bytes on the stacks of node 0 of the source of the process, and
// gives their addresses.
template <std::size_t Count>
[[nodiscard]] core::FixedList<std::uintptr_t, Count> free_spans(std::size_t bytes) noexcept {
    core::FixedList<std::uintptr_t, Count> places{};
    core::FixedList<alloc::NodeSpan, Count> spans{};
    for (std::size_t index = 0; index < Count; ++index) {
        alloc::NodeSpan span =
            alloc::mint_node_span(alloc_of_test(), on_node_zero(bytes)).expect("the host maps a span of the case");
        static_cast<void>(places.append(span.address()).expect("the list has room for each address"));
        static_cast<void>(spans.append(std::move(span)).expect("the list has room for each span"));
    }
    return places;
}

// The end of a case of the plan refuse: a clean exit, or a host that refuses the filter.
void require_exit_with_filter(TestRunnerCtx const& test, fp::ChildReport const& report) {
    if (report.is_exit_with(kNoFilter)) {
        core::report(core::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
        return;
    }
    require_clean_exit(test, report);
}

// The kernel refuses each unmap after the first ones.  The take gives its error, and each span that
// it did not unmap is free as before: it is poisoned, the next takes get it, and its release by an
// address finds its record.
void refused_unmap_keeps_each_span(TestRunnerCtx const& test, std::uint32_t first_ones) {
    using BlockBytes = alloc::BlockBytes<64>;
    fp::ChildReport const report = run_child(test, [&test, first_ones](fp::ForkedChild const& forked) noexcept {
        core::FixedList<std::uintptr_t, kFreeSpans> const places = free_spans<kFreeSpans>(4 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kRoomOfNoSpan).is_ok());
        alloc::SpanCounts const before = alloc::process_span_counts();
        unmaps_left.store_release(first_ones);
        refused_bytes.store_release(4 * kMiB);
        unmap_plan.store_release(UnmapPlan::refuse);
        CRUCIBLE_TEST_ASSERT(test, alloc::mint_node_span(alloc_of_test(), on_node_zero(60 * kMiB))
                                       .is_err_and([](alloc::AllocError error) noexcept {
                                           return error == alloc::AllocError::out_of_memory;
                                       }));
        alloc::SpanCounts const after = alloc::process_span_counts();
        CRUCIBLE_TEST_ASSERT(test, after.unmaps == before.unmaps + first_ones);
        CRUCIBLE_TEST_ASSERT(test, after.stack_gives == before.stack_gives && after.fresh_maps == before.fresh_maps);
        std::size_t poisoned = 0;
        for (std::uintptr_t const place : places)
            poisoned += std::size_t{os::is_poisoned_at(place)};
        CRUCIBLE_TEST_ASSERT(test, poisoned == (os::kPoisonEndsAccess ? kFreeSpans - first_ones : 0));
        core::FixedList<Bytes, kFreeSpans> blocks{};
        for (std::size_t index = first_ones; index < kFreeSpans; ++index) {
            Bytes block = ::foundation::try_mint_aligned_bytes_zeroed(alloc_of_test(), BlockBytes::constant<4 * kMiB>())
                              .expect("a free span serves the block");
            write_ends(block);
            CRUCIBLE_TEST_ASSERT(test, blocks.append(std::move(block)).is_ok());
        }
        CRUCIBLE_TEST_ASSERT(test, try_take<4 * kMiB>().is_err());
        CRUCIBLE_TEST_ASSERT(test, alloc::process_span_counts().fresh_maps == before.fresh_maps);
    });
    require_exit_with_filter(test, report);
}

// The kernel refuses the mapping of 60 MiB, and the take unmaps a small span.  Another thread gives a
// span of 64 MiB in that time.  The take gets that span, and it unmaps no other one.
void given_span_serves_in_place_of_an_unmap(TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [&test](fp::ForkedChild const& forked) noexcept {
        static_cast<void>(free_spans<kFreeSpans>(4 * kMiB));
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto giver = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                         {
                             alloc::NodeSpan const held =
                                 alloc::mint_node_span(alloc_of_test(), on_node_zero(64 * kMiB))
                                     .expect("the host maps the span of the giver");
                             static_cast<void>(takers_ready.fetch_add_acq_rel(1));
                             wait_for(is_gift_due);
                         }
                         is_gift_given.store_release(1);
                     }).expect("the host starts the thread of the case");
        wait_for(takers_ready);
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kRoomOfNoSpan).is_ok());
        alloc::SpanCounts const before = alloc::process_span_counts();
        unmap_plan.store_release(UnmapPlan::gift);
        CRUCIBLE_TEST_ASSERT(test, alloc::mint_node_span(alloc_of_test(), on_node_zero(60 * kMiB)).is_ok());
        alloc::SpanCounts const after = alloc::process_span_counts();
        CRUCIBLE_TEST_ASSERT(test, after.unmaps == before.unmaps + 1 && after.fresh_maps == before.fresh_maps);
        CRUCIBLE_TEST_ASSERT(test, after.stack_takes == before.stack_takes + 1);
        std::move(giver).join();
    });
    require_clean_exit(test, report);
    pass(test, "  given_span_serves_in_place_of_an_unmap: PASSED\n");
}

// The kernel refuses the unmaps of two kept spans again.  The unmap of the second one stands still, and a
// take of another thread gets the first one in that time.
void take_beside_a_refused_unmap_gets_a_kept_span(TestRunnerCtx const& test) {
    constexpr std::size_t kKept = os::kSpanPlacePeriod.raw() + 4 * kMiB;
    constexpr std::size_t kOther = os::kSpanPlacePeriod.raw() + 8 * kMiB;
    fp::ChildReport const report = run_child(test, [&test](fp::ForkedChild const& /*forked*/) noexcept {
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto taker = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                         TestRunnerCtx const context{::foundation::effects::testing::test()};
                         static_cast<void>(takers_ready.fetch_add_acq_rel(1));
                         wait_for(is_gift_due);
                         std::uint64_t const fresh_maps = alloc::process_span_counts().fresh_maps;
                         CRUCIBLE_TEST_ASSERT(context, take_interleaved(kKept).is_ok());
                         CRUCIBLE_TEST_ASSERT(context, alloc::process_span_counts().fresh_maps == fresh_maps);
                         is_gift_given.store_release(1);
                     }).expect("the host starts the thread of the case");
        wait_for(takers_ready);
        // The thread of the case started before, so it has no filter.
        refused_bytes.store_release(core::narrow<std::uint32_t>(kKept).expect("the bytes fit the word of a filter"));
        refuse_unmaps_from_now();
        {
            SpanTaken const first = take_interleaved(kKept);
            SpanTaken const second = take_interleaved(kKept);
            CRUCIBLE_TEST_ASSERT(test, first.is_ok() && second.is_ok());
        }
        {
            // The unmap of this span works at the end of the scope, and the two after it are refused.
            SpanTaken const other = take_interleaved(kOther);
            CRUCIBLE_TEST_ASSERT(test, other.is_ok());
            unmaps_left.store_release(2);
            unmap_plan.store_release(UnmapPlan::gift);
        }
        CRUCIBLE_TEST_ASSERT(test, is_gift_given.load_acquire() == 1);
        std::move(taker).join();
    });
    if (report.is_exit_with(kNoFilter)) {
        core::report(core::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
        return;
    }
    require_clean_exit(test, report);
    pass(test, "  take_beside_a_refused_unmap_gets_a_kept_span: PASSED\n");
}

// A refused take has the turn and unmaps a free span.  A step of the purge runs on another thread in
// that time, and it takes one of the free spans and not each of them.  The span is on a stack again
// before the take goes on, so the take unmaps each of the spans before it gives its refusal.
void step_beside_a_refused_take_holds_one_span(TestRunnerCtx const& test) {
    // The free spans have the bytes of the request, so the take unmaps them.  The request needs one
    // period of the places of spans more, so it does not fit after the last unmap.
    constexpr std::size_t kSpans = 16;
    constexpr std::size_t kWanted = kSpans * 4 * kMiB;
    static_assert(kRoomOfNoSpan.raw() < os::kSpanPlacePeriod.raw() && 4 * kMiB < alloc::kSpanPurgeBytesPerStep.raw());
    fp::ChildReport const report = run_child(test, [&test](fp::ForkedChild const& forked) noexcept {
        static_cast<void>(free_spans<kSpans>(4 * kMiB));
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto purging = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                           TestRunnerCtx const context{::foundation::effects::testing::test()};
                           ::fixy::Box<::fixy::pages::HostChunkPurger> purger =
                               ::fixy::pages::mint_host_chunk_purger(context, ::fixy::pages::kHostChunkDecay)
                                   .expect("no other purger of the host lives in the case");
                           constexpr alloc::FlipNews kNews = alloc::FlipNews::heaps_too;
                           while (purger->step(context, kNews).progress == alloc::PurgeProgress::carried) {}
                           static_cast<void>(takers_ready.fetch_add_acq_rel(1));
                           wait_for(is_gift_due);
                           alloc::PurgeStep const step = purger->step(context, kNews);
                           CRUCIBLE_TEST_ASSERT(context, step.census.purged_spans.raw() == 1);
                           CRUCIBLE_TEST_ASSERT(context, step.progress == alloc::PurgeProgress::carried);
                           is_gift_given.store_release(1);
                       }).expect("the host starts the thread of the purger");
        wait_for(takers_ready);
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kRoomOfNoSpan).is_ok());
        std::uint64_t const unmaps = alloc::process_span_counts().unmaps;
        unmap_plan.store_release(UnmapPlan::gift);
        CRUCIBLE_TEST_ASSERT(test, alloc::mint_node_span(alloc_of_test(), on_node_zero(kWanted)).is_err());
        CRUCIBLE_TEST_ASSERT(test, alloc::process_span_counts().unmaps == unmaps + kSpans);
        std::move(purging).join();
    });
    require_clean_exit(test, report);
    pass(test, "  step_beside_a_refused_take_holds_one_span: PASSED\n");
}

// The answer of a take on its thread.
enum class TakeState : std::uint8_t {
    running,
    served,
    refused,
};

// A thread of a case: the word that starts its take, the word that is not zero for a span with a
// stack, and the answer.
struct TakerWords final {
    core::Atomic<std::uint32_t> is_allowed{0};
    core::Atomic<std::uint32_t> has_stack{0};
    core::Atomic<TakeState> state{TakeState::running};

    [[nodiscard]] TakeState answer() const noexcept { return state.load_acquire(); }
    void wait_for_answer() const noexcept {
        while (answer() == TakeState::running)
            CRUCIBLE_SPIN_PAUSE;
    }
};
constinit TakerWords first_taker{};
constinit TakerWords second_taker{};
constinit core::Atomic<std::uint32_t> is_case_over{0};

// Takes a span of 20 MiB when the case allows it, and holds it to the end of the case.  The span is
// interleaved, or it is one of node 0, which has a stack.
void run_taker(TakerWords& words) noexcept {
    static_cast<void>(takers_ready.fetch_add_acq_rel(1));
    wait_for(words.is_allowed);
    SpanTaken const taken = words.has_stack.load_acquire() == 0
                              ? take_interleaved(20 * kMiB)
                              : alloc::mint_node_span(alloc_of_test(), on_node_zero(20 * kMiB));
    words.state.store_release(taken.is_ok() ? TakeState::served : TakeState::refused);
    wait_for(is_case_over);
}

// Spins until the clock has count reads in all, or until the second taker has its answer.  A take
// that waits for the turn reads the clock in each round.
void wait_for_reads_or_answer(std::uint32_t count) noexcept {
    while (clock_reads.load_acquire() < count && second_taker.answer() == TakeState::running)
        CRUCIBLE_SPIN_PAUSE;
}

// The same wait for a count of the sleeps in all.
void wait_for_sleeps_or_answer(std::uint32_t count) noexcept {
    while (clock_sleeps.load_acquire() < count && second_taker.answer() == TakeState::running)
        CRUCIBLE_SPIN_PAUSE;
}

using HeldSpan = core::Option<alloc::NodeSpan>;

// Runs a case in a child: Spans free spans of 128 MiB, a room that no span fits, and two threads.
// The first one has the turn and stops in its first unmap, and then the case runs on this thread.
// The case gets a live span of 64 MiB, which it can give back.  It allows the second taker when it
// needs one, and it releases the first one.
template <std::size_t Spans, class Case>
void run_with_a_stopped_holder(TestRunnerCtx const& test, Case const& body) {
    fp::ChildReport const report = run_child(test, [&test, &body](fp::ForkedChild const& forked) noexcept {
        static_cast<void>(free_spans<Spans>(128 * kMiB));
        HeldSpan held = HeldSpan::some(
            alloc::mint_node_span(alloc_of_test(), on_node_zero(64 * kMiB)).expect("the host maps the live span"));
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto first = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                         run_taker(first_taker);
                     }).expect("the host starts the first thread of the case");
        auto second = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                          run_taker(second_taker);
                      }).expect("the host starts the second thread of the case");
        while (takers_ready.load_acquire() != 2)
            CRUCIBLE_SPIN_PAUSE;
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kRoomOfNoSpan).is_ok());
        stated_clock.store_release(kStartOfClock);
        unmap_plan.store_release(UnmapPlan::hold);
        first_taker.is_allowed.store_release(1);
        wait_for(is_holder_stopped);
        // The first taker found the turn free, so it read no clock.
        CRUCIBLE_TEST_ASSERT(test, clock_reads.load_acquire() == 0);
        body(held);
        first_taker.wait_for_answer();
        CRUCIBLE_TEST_ASSERT(test, first_taker.answer() == TakeState::served);
        second_taker.is_allowed.store_release(1);
        is_case_over.store_release(1);
        std::move(first).join();
        std::move(second).join();
    });
    require_clean_exit(test, report);
}

// One free span makes the room for both takes.  While the first take holds it, the second one finds
// no free span, so it is served only because it waits for the turn and then maps again.
void refused_takes_take_turns(TestRunnerCtx const& test) {
    run_with_a_stopped_holder<1>(test, [&test](HeldSpan const&) noexcept {
        std::uint64_t const unmaps = alloc::process_span_counts().unmaps;
        second_taker.is_allowed.store_release(1);
        wait_for_reads_or_answer(3);
        // The clock did not move, so the wait is still a spin.
        CRUCIBLE_TEST_ASSERT(test, clock_sleeps.load_acquire() == 0);
        stated_clock.store_release(kStartOfClock + alloc::kRefusalTurnSpin.raw());
        wait_for_sleeps_or_answer(1);
        CRUCIBLE_TEST_ASSERT(test, second_taker.answer() == TakeState::running);
        is_holder_released.store_release(1);
        second_taker.wait_for_answer();
        CRUCIBLE_TEST_ASSERT(test, second_taker.answer() == TakeState::served);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_span_counts().unmaps == unmaps + 1);
    });
    pass(test, "  refused_takes_take_turns: PASSED\n");
}

// The holder of the turn stays stopped.  The second take waits while the clock shows one nanosecond
// less than kRefusalTurnWait, and it goes on at kRefusalTurnWait with the other free span.  The turn
// is free after the holder ends, so a later refused take reads no clock.
void stopped_holder_delays_for_the_stated_time(TestRunnerCtx const& test) {
    run_with_a_stopped_holder<2>(test, [&test](HeldSpan const&) noexcept {
        second_taker.is_allowed.store_release(1);
        wait_for_reads_or_answer(3);
        stated_clock.store_release(kStartOfClock + alloc::kRefusalTurnWait.raw() - 1);
        wait_for_reads_or_answer(clock_reads.load_acquire() + 3);
        CRUCIBLE_TEST_ASSERT(test, second_taker.answer() == TakeState::running);
        stated_clock.store_release(kStartOfClock + alloc::kRefusalTurnWait.raw());
        second_taker.wait_for_answer();
        CRUCIBLE_TEST_ASSERT(test, second_taker.answer() == TakeState::served);
        CRUCIBLE_TEST_ASSERT(test, first_taker.answer() == TakeState::running);
        is_holder_released.store_release(1);
        first_taker.wait_for_answer();
        std::uint32_t const reads = clock_reads.load_acquire();
        CRUCIBLE_TEST_ASSERT(test, take_interleaved(300 * kMiB).is_err());
        CRUCIBLE_TEST_ASSERT(test, clock_reads.load_acquire() == reads);
    });
    pass(test, "  stopped_holder_delays_for_the_stated_time: PASSED\n");
}

// A take that waits for the turn searches the stacks after each sleep.  The holder stays stopped and
// the clock stays inside the wait, so only such a search can serve the second take.
void given_span_ends_the_wait_for_the_turn(TestRunnerCtx const& test) {
    run_with_a_stopped_holder<1>(test, [&test](HeldSpan& held) noexcept {
        alloc::SpanCounts const before = alloc::process_span_counts();
        second_taker.has_stack.store_release(1);
        second_taker.is_allowed.store_release(1);
        wait_for_reads_or_answer(1);
        stated_clock.store_release(kStartOfClock + alloc::kRefusalTurnSpin.raw());
        wait_for_sleeps_or_answer(1);
        CRUCIBLE_TEST_ASSERT(test, second_taker.answer() == TakeState::running);
        static_cast<void>(held.take());
        // A sleep that ran at the give ends, and the search after it finds the span.  Without such a
        // search, the sleeps go on.
        wait_for_sleeps_or_answer(clock_sleeps.load_acquire() + 3);
        CRUCIBLE_TEST_ASSERT(test, second_taker.answer() == TakeState::served);
        CRUCIBLE_TEST_ASSERT(test, first_taker.answer() == TakeState::running);
        alloc::SpanCounts const after = alloc::process_span_counts();
        CRUCIBLE_TEST_ASSERT(test, after.fresh_maps == before.fresh_maps && after.unmaps == before.unmaps);
        is_holder_released.store_release(1);
    });
    pass(test, "  given_span_ends_the_wait_for_the_turn: PASSED\n");
}

// The holder of the turn stays stopped, and each read moves the clock by a quarter of the longest
// wait.  The first request of a door waits for five reads: the start and four quarters.  The second
// request, which asks for the reason, reads no clock.
void second_request_waits_for_no_turn(TestRunnerCtx const& test) {
    run_with_a_stopped_holder<1>(test, [&test](HeldSpan const&) noexcept {
        clock_step.store_release(alloc::kRefusalTurnWait.raw() / 4);
        CRUCIBLE_TEST_ASSERT(test, try_take<kSpanBytes>().is_err());
        CRUCIBLE_TEST_ASSERT(test, clock_reads.load_acquire() == 5);
        is_holder_released.store_release(1);
    });
    pass(test, "  second_request_waits_for_no_turn: PASSED\n");
}

// No unmap makes room for more bytes than the memory and the swap of the host.  So such a request
// gives its error while the holder of the turn stays stopped, with no read of the clock.
void request_past_the_host_waits_for_no_turn(TestRunnerCtx const& test) {
    if (os::read_host_memory().expect("the kernel tells the memory of the host").raw() >= alloc::kMaxBlockBytes) {
        core::report(core::Sink::Err,
                     "request_past_the_host_waits_for_no_turn: SKIPPED (the memory of the host holds the block)\n");
        return;
    }
    run_with_a_stopped_holder<1>(test, [&test](HeldSpan const&) noexcept {
        clock_step.store_release(alloc::kRefusalTurnWait.raw());
        CRUCIBLE_TEST_ASSERT(test, alloc::mint_node_span(alloc_of_test(), on_node_zero(alloc::kMaxBlockBytes))
                                       .is_err_and([](alloc::AllocError error) noexcept {
                                           return error == alloc::AllocError::out_of_memory;
                                       }));
        CRUCIBLE_TEST_ASSERT(test, clock_reads.load_acquire() == 0);
        is_holder_released.store_release(1);
    });
    pass(test, "  request_past_the_host_waits_for_no_turn: PASSED\n");
}

// The child of a fork does not have the thread that holds the turn.  Its take reads no clock, so it
// does not wait.  Each read of the child moves the clock past the wait, so a take that waits ends
// too.
void child_of_a_fork_takes_the_turn(TestRunnerCtx const& test) {
    run_with_a_stopped_holder<2>(test, [&test](HeldSpan const&) noexcept {
        fp::ChildReport const report = run_child(test, [&test] noexcept {
            std::uint32_t const reads = clock_reads.load_acquire();
            clock_step.store_release(alloc::kRefusalTurnWait.raw());
            CRUCIBLE_TEST_ASSERT(test, take_interleaved(20 * kMiB).is_ok());
            CRUCIBLE_TEST_ASSERT(test, clock_reads.load_acquire() == reads);
        });
        require_clean_exit(test, report);
        is_holder_released.store_release(1);
        first_taker.wait_for_answer();
        second_taker.is_allowed.store_release(1);
        second_taker.wait_for_answer();
        CRUCIBLE_TEST_ASSERT(test, second_taker.answer() == TakeState::served);
    });
    pass(test, "  child_of_a_fork_takes_the_turn: PASSED\n");
}

constexpr alloc::SpanStack kFlippedStack{alloc::NodeStackIndex{core::StaticIndex<0>{}},
                                         alloc::SpanClass{core::StaticIndex<1>{}}};
static_assert(alloc::span_class_bytes(kFlippedStack.span_class).raw() == kFlippedBytes);

// The address of the span that the taker of an open flip got.
constinit core::Atomic<std::uint64_t> flip_take_place{0};

// Runs a case in a child whose one free span is in the middle of a flip: it is on no stack.  A
// thread takes a span of its class when the case allows it.  The first body runs during the flip.
// The second one runs after the flip and the take, and it gets the address of the free span.
template <class During, class After>
void run_with_an_open_flip(TestRunnerCtx const& test, During const& during, After const& after) {
    fp::ChildReport const report = run_child(test, [&during, &after] noexcept {
        core::FixedList<std::uintptr_t, 1> const places = free_spans<1>(kFlippedBytes);
        std::uint64_t const place = *places.get(0).expect("the list holds the address of the free span");
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto taker = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                         wait_for(second_taker.is_allowed);
                         SpanTaken const taken = alloc::mint_node_span(alloc_of_test(), on_node_zero(kFlippedBytes));
                         flip_take_place.store_release(taken.match(
                             [](alloc::NodeSpan const& span) noexcept -> std::uint64_t { return span.address(); },
                             [](alloc::AllocError) noexcept -> std::uint64_t { return 0; }));
                         second_taker.state.store_release(taken.is_ok() ? TakeState::served : TakeState::refused);
                     }).expect("the host starts the thread of the case");
        stated_clock.store_release(kStartOfClock);
        ::foundation::heap::RootTesting::with_open_flip(::foundation::effects::testing::test(), kFlippedStack, during);
        second_taker.is_allowed.store_release(1);
        std::move(taker).join();
        after(place);
    });
    require_clean_exit(test, report);
}

// Lets the taker start, and waits until it reads the clock for one nanosecond less than the longest
// wait of a flip.
void wait_until_the_last_moment(TestRunnerCtx const& test) noexcept {
    second_taker.is_allowed.store_release(1);
    wait_for_reads_or_answer(3);
    stated_clock.store_release(kStartOfClock + alloc::kSpanFlipWait.raw() - 1);
    wait_for_reads_or_answer(clock_reads.load_acquire() + 3);
    CRUCIBLE_TEST_ASSERT(test, second_taker.answer() == TakeState::running);
}

// The flip ends at the last moment of the wait, and the take gets the free span in place of a fresh
// one.
void take_waits_for_the_end_of_a_flip(TestRunnerCtx const& test) {
    run_with_an_open_flip(
        test, [&test] noexcept { wait_until_the_last_moment(test); },
        [&test](std::uint64_t place) noexcept {
            CRUCIBLE_TEST_ASSERT(test, flip_take_place.load_acquire() == place);
            CRUCIBLE_TEST_ASSERT(test, alloc::process_span_counts().fresh_maps == 1);
        });
    pass(test, "  take_waits_for_the_end_of_a_flip: PASSED\n");
}

// The purger stays stopped in the middle of the flip.  The take goes on at kSpanFlipWait with a fresh
// span.
void stopped_flip_delays_for_the_stated_time(TestRunnerCtx const& test) {
    run_with_an_open_flip(
        test,
        [&test] noexcept {
            wait_until_the_last_moment(test);
            stated_clock.store_release(kStartOfClock + alloc::kSpanFlipWait.raw());
            second_taker.wait_for_answer();
            CRUCIBLE_TEST_ASSERT(test, second_taker.answer() == TakeState::served);
        },
        [&test](std::uint64_t place) noexcept {
            CRUCIBLE_TEST_ASSERT(test, flip_take_place.load_acquire() != place);
            CRUCIBLE_TEST_ASSERT(test, alloc::process_span_counts().fresh_maps == 2);
        });
    pass(test, "  stopped_flip_delays_for_the_stated_time: PASSED\n");
}

// The child of a fork does not have the purger that stopped in the middle of the flip.  Its take
// reads no clock, so it does not wait.  The flip took the free span off each stack, so the take maps a
// fresh one.
void child_of_a_fork_waits_for_no_flip(TestRunnerCtx const& test) {
    run_with_an_open_flip(
        test,
        [&test] noexcept {
            fp::ChildReport const report = run_child(test, [&test] noexcept {
                clock_step.store_release(alloc::kSpanFlipWait.raw());
                CRUCIBLE_TEST_ASSERT(test, alloc::mint_node_span(alloc_of_test(), on_node_zero(kFlippedBytes)).is_ok());
                CRUCIBLE_TEST_ASSERT(test, alloc::process_span_counts().fresh_maps == 2);
                CRUCIBLE_TEST_ASSERT(test, clock_reads.load_acquire() == 0);
            });
            require_clean_exit(test, report);
        },
        [&test](std::uint64_t place) noexcept { CRUCIBLE_TEST_ASSERT(test, flip_take_place.load_acquire() == place); });
    pass(test, "  child_of_a_fork_waits_for_no_flip: PASSED\n");
}

// The first flip moved the span of 8 MiB.  The second one stands still at the stack of 4 MiB, and a
// take of 8 MiB finds its span on the older stack with no read of the clock.
void take_with_an_older_span_waits_for_no_flip(TestRunnerCtx const& test) {
    constexpr std::size_t kOlderBytes = 2 * kFlippedBytes;
    constexpr alloc::SpanStack kOlderStack{kFlippedStack.node, alloc::SpanClass{core::StaticIndex<2>{}}};
    fp::ChildReport const report = run_child(test, [&test] noexcept {
        static_cast<void>(free_spans<1>(kFlippedBytes));
        core::FixedList<std::uintptr_t, 1> const places = free_spans<1>(kOlderBytes);
        std::uint64_t const place = *places.get(0).expect("the list holds the address of the free span");
        ::foundation::effects::Test const context = ::foundation::effects::testing::test();
        ::foundation::heap::RootTesting::with_open_flip(context, kOlderStack, [] noexcept {});
        stated_clock.store_release(kStartOfClock);
        clock_step.store_release(alloc::kSpanFlipWait.raw());
        ::foundation::heap::RootTesting::with_open_flip(context, kFlippedStack, [&test, place] noexcept {
            alloc::NodeSpan const span =
                alloc::mint_node_span(alloc_of_test(), on_node_zero(kOlderBytes)).expect("the older span");
            CRUCIBLE_TEST_ASSERT(test, span.address() == place && clock_reads.load_acquire() == 0);
        });
    });
    require_clean_exit(test, report);
    pass(test, "  take_with_an_older_span_waits_for_no_flip: PASSED\n");
}

// The purger stops before the decommit of the three free spans, which it has in its hand.  Three takes
// get fresh spans in that time, and the decommit does not touch them.  Then the old spans are purged.
void takes_during_a_decommit_get_other_spans(TestRunnerCtx const& test) {
    constexpr std::size_t kSpans = 3;
    static_assert(kSpans * kFlippedBytes <= alloc::kSpanPurgeBytesPerStep.raw());
    fp::ChildReport const report = run_child(test, [&test] noexcept {
        core::FixedList<std::uintptr_t, kSpans> const places = free_spans<kSpans>(kFlippedBytes);
        auto const is_old_place = [&places](alloc::NodeSpan const& span) noexcept {
            bool is_old = false;
            for (std::uintptr_t const place : places)
                is_old = is_old || span.address() == place;
            return is_old;
        };
        plan_decommit(DecommitPlan::hold, kSpans * kFlippedBytes);
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto thread = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                          TestRunnerCtx const context{::foundation::effects::testing::test()};
                          ::fixy::Box<::fixy::pages::HostChunkPurger> purger =
                              ::fixy::pages::mint_host_chunk_purger(context, ::fixy::pages::kHostChunkDecay)
                                  .expect("no other purger of the host lives in the case");
                          CRUCIBLE_TEST_ASSERT(context, purger->trim(context).purged_spans.raw() == kSpans);
                      }).expect("the host starts the thread of the purger");
        wait_for(is_purger_stopped);
        core::FixedList<alloc::NodeSpan, 2 * kSpans> taken{};
        while (taken.size() < kSpans) {
            alloc::NodeSpan span =
                alloc::mint_node_span(alloc_of_test(), on_node_zero(kFlippedBytes)).expect("the host maps a span");
            CRUCIBLE_TEST_ASSERT(test, !is_old_place(span));
            core::fill(span.view(), kStamp);
            static_cast<void>(taken.append(std::move(span)).expect("the list has room for each span"));
        }
        is_purger_released.store_release(1);
        std::move(thread).join();
        while (taken.size() < 2 * kSpans) {
            alloc::NodeSpan span =
                alloc::mint_node_span(alloc_of_test(), on_node_zero(kFlippedBytes)).expect("a purged span");
            CRUCIBLE_TEST_ASSERT(test, is_old_place(span));
            static_cast<void>(taken.append(std::move(span)).expect("the list has room for each span"));
        }
        CRUCIBLE_TEST_ASSERT(test, alloc::process_span_counts().fresh_maps == 2 * kSpans);
        while (taken.size() != 0) {
            alloc::NodeSpan span = taken.take_last().expect("the list holds a span");
            std::uint8_t const wanted = taken.size() < kSpans ? kStamp : std::uint8_t{0};
            CRUCIBLE_TEST_ASSERT(test, ::crucible::test::holds_only(span.view(), wanted));
        }
    });
    require_clean_exit(test, report);
    pass(test, "  takes_during_a_decommit_get_other_spans: PASSED\n");
}

// The one purger of the source of the next case.
class CasePurger final {
public:
    [[nodiscard]] static alloc::PurgeStep step(alloc::SpanSource& source) noexcept {
        alloc::SpanPurgeWriter<CasePurger> const writer{};
        return source.purge_older(writer);
    }
    static void flip(alloc::SpanSource& source) noexcept {
        alloc::SpanPurgeWriter<CasePurger> const writer{};
        source.flip(writer);
    }
    [[nodiscard]] static alloc::PurgeStep step(alloc::ChunkSource& source) noexcept {
        alloc::ChunkPurgeWriter<CasePurger> const writer{};
        return source.purge_step(writer);
    }
};

// The chunks of a case at rest.  The next step of the purge takes the chunks of_step, which are
// adjacent and as many as a step can have, and it leaves other.  With no purge, the takes give the
// chunks of_step from the last one to the first one, and then other.
struct RestingChunks final {
    core::FixedList<alloc::OwnedChunk, alloc::kPurgeBatch> of_step;
    alloc::OwnedChunk other;
};

// The chunks of a case in the order of the takes with no purge.
using ChunksInOrder = core::FixedList<alloc::OwnedChunk, alloc::kPurgeBatch + 1>;

[[nodiscard]] ChunksInOrder order_of_takes(RestingChunks const& chunks) noexcept {
    ChunksInOrder order{};
    for (std::size_t left = chunks.of_step.size(); left > 0; --left) {
        alloc::OwnedChunk const chunk = *chunks.of_step.get(left - 1).expect("a position below the size");
        static_cast<void>(order.append(chunk).expect("the list holds each chunk of the case"));
    }
    static_cast<void>(order.append(chunks.other).expect("the list holds each chunk of the case"));
    return order;
}

constexpr os::NumaNodeId kNodeZero = os::NumaNodeId::constant<0>();

[[nodiscard]] alloc::ChunkOwner owner_of_case() noexcept { return alloc::owner_entry_of(alloc::HeapId{3}); }

[[nodiscard]] alloc::Window reserve_case_window() noexcept {
    alloc::WindowDiagnostic diagnostic{};
    return alloc::reserve_window(os::ReserveCap{4 * kGiB}, core::to(diagnostic)).expect("the host gives 4 GiB");
}

// Releases the chunks, so that the takes give them in the order of order_of_takes.
void release_chunks_of_case(alloc::ChunkSource& source, RestingChunks const& chunks) noexcept {
    source.release_chunk(chunks.other, kNodeZero).expect("a chunk of the case holds no slab");
    for (alloc::OwnedChunk const& chunk : chunks.of_step)
        source.release_chunk(chunk, kNodeZero).expect("a chunk of the case holds no slab");
}

[[nodiscard]] RestingChunks rest_chunks_of_a_step(TestRunnerCtx const& test, alloc::ChunkSource& source) noexcept {
    static_assert(alloc::kPurgeBatch * alloc::kChunkBytes == kChunkStepBytes);
    auto const start = [&test, &source]() noexcept {
        alloc::OwnedChunk const chunk =
            source.start_chunk(source.claim_chunk().expect("the window holds a chunk"), owner_of_case());
        core::fill(::fixy::pages::bytes_of_chunk(test, source, chunk).expect("an owned chunk"), kStamp);
        return chunk;
    };
    core::FixedList<alloc::OwnedChunk, alloc::kPurgeBatch> of_step{};
    while (of_step.size() < alloc::kPurgeBatch)
        static_cast<void>(of_step.append(start()).expect("the list holds the chunks of a step"));
    RestingChunks const chunks{.of_step = of_step, .other = start()};
    release_chunks_of_case(source, chunks);
    CRUCIBLE_TEST_ASSERT(test, CasePurger::step(source).progress == alloc::PurgeProgress::flipped);
    return chunks;
}

// Runs the body while a step of the purge stands still before its decommit of the chunks of_step.
template <class Body>
void run_beside_a_held_step(alloc::ChunkSource& source, Body body) noexcept {
    plan_decommit(DecommitPlan::hold, kChunkStepBytes);
    ::fixy::thread::run_joined_raw_probe(
        ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, TestRunnerCtx{::foundation::effects::testing::test()},
        "the source under test is the state of the case", ::fixy::thread::ThreadOptions{},
        [&source] noexcept { static_cast<void>(CasePurger::step(source)); },
        [&body] noexcept {
            wait_for(is_purger_stopped);
            body();
            is_purger_released.store_release(1);
        })
        .expect("the host starts the two threads of the case");
}

// True when the take gives the chunk and its first and last bytes read zero.
[[nodiscard]] bool take_gives_zeroed(TestRunnerCtx const& test, alloc::ChunkSource& source,
                                     alloc::OwnedChunk wanted) noexcept {
    alloc::OwnedChunk const taken = source.take_dirty_chunk(kNodeZero, owner_of_case()).expect("a chunk at rest");
    core::View<std::uint8_t> const bytes =
        ::fixy::pages::bytes_of_chunk(test, source, taken).expect("an owned chunk lies in a committed extent");
    return taken.chunk() == wanted.chunk() && *bytes.get(0).expect("the first byte") == 0
        && *bytes.get(bytes.size() - 1).expect("the last byte") == 0;
}

// The chunks on top of the stack are in the hand of a step, as many as a step can have.  A take
// passes over them and gets the one below them, and the next take finds none and does not wait.
// The chunks of the step keep their places, so the later takes give them in their order, with no
// page left.
void take_passes_over_the_chunks_of_a_step(TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [&test] noexcept {
        alloc::ChunkSource source{reserve_case_window()};
        RestingChunks const chunks = rest_chunks_of_a_step(test, source);
        run_beside_a_held_step(source, [&test, &source, &chunks] noexcept {
            alloc::OwnedChunk const taken =
                source.take_dirty_chunk(kNodeZero, owner_of_case()).expect("the chunk below the ones of the step");
            CRUCIBLE_TEST_ASSERT(test, taken.chunk() == chunks.other.chunk());
            CRUCIBLE_TEST_ASSERT(test, source.take_dirty_chunk(kNodeZero, owner_of_case()).is_none());
            CRUCIBLE_TEST_ASSERT(test, source.takes_beside_a_step().raw() == 2);
        });
        for (std::size_t left = chunks.of_step.size(); left > 0; --left) {
            alloc::OwnedChunk const wanted = *chunks.of_step.get(left - 1).expect("a position below the size");
            CRUCIBLE_TEST_ASSERT(test, take_gives_zeroed(test, source, wanted));
        }
        CRUCIBLE_TEST_ASSERT(test, source.take_dirty_chunk(kNodeZero, owner_of_case()).is_none());
        CRUCIBLE_TEST_ASSERT(test, source.takes_beside_a_step().raw() == 2);
    });
    require_clean_exit(test, report);
    pass(test, "  take_passes_over_the_chunks_of_a_step: PASSED\n");
}

// A fork while a step has its chunks in its hand.  No thread of the child ends that step, so the
// child takes these chunks as dirty ones, in the order of the stack, and its own purge serves them
// again.  The parent sees nothing of it.
void child_takes_the_chunks_of_a_stopped_step(TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [&test] noexcept {
        os::arm_fork_epoch().expect("the C library registers the fork handlers of the base");
        alloc::ChunkSource source{reserve_case_window()};
        RestingChunks const chunks = rest_chunks_of_a_step(test, source);
        ChunksInOrder const order = order_of_takes(chunks);
        alloc::OwnedChunk const on_top = *order.get(0).expect("the first chunk of the takes");
        run_beside_a_held_step(source, [&test, &source, &chunks, &order, on_top] noexcept {
            fp::ChildReport const forked = run_child(test, [&test, &source, &chunks, &order, on_top] noexcept {
                for (alloc::OwnedChunk const& wanted : order) {
                    alloc::OwnedChunk const taken =
                        source.take_dirty_chunk(kNodeZero, owner_of_case()).expect("a chunk at rest");
                    CRUCIBLE_TEST_ASSERT(test, taken.chunk() == wanted.chunk());
                    core::fill(::fixy::pages::bytes_of_chunk(test, source, taken).expect("an owned chunk"), kStamp);
                }
                CRUCIBLE_TEST_ASSERT(test, source.takes_beside_a_step().raw() == 0);
                release_chunks_of_case(source, chunks);
                std::size_t purged = 0;
                for (std::uint32_t flips = 0; flips < 2;) {
                    alloc::PurgeStep const step = CasePurger::step(source);
                    purged += step.census.purged_chunks.raw();
                    if (step.progress == alloc::PurgeProgress::flipped) ++flips;
                }
                CRUCIBLE_TEST_ASSERT(test, purged == order.size() && take_gives_zeroed(test, source, on_top));
            });
            require_clean_exit(test, forked);
        });
        CRUCIBLE_TEST_ASSERT(test, take_gives_zeroed(test, source, on_top));
        CRUCIBLE_TEST_ASSERT(test, source.takes_beside_a_step().raw() == 0);
    });
    require_clean_exit(test, report);
    pass(test, "  child_takes_the_chunks_of_a_stopped_step: PASSED\n");
}

// The threads of the next case, the chunks that each one holds, and the rounds of each one.
constexpr std::uint32_t kClaimers = 8;
constexpr std::uint32_t kHeldChunks = 4;
constexpr std::uint32_t kClaimRounds = 5000;
constinit core::Atomic<std::uint32_t> fresh_claims{0};
constinit core::Atomic<std::uint32_t> first_takes{0};
constinit core::Atomic<std::uint32_t> ended_claimers{0};

// Eight threads take chunks as the root of the allocator does, beside a purger that takes one step
// after the other: each one releases a chunk and takes one, and it claims a fresh chunk when the
// take finds none.  The first step stands still until each thread ended its first take, so a take
// meets the chunks of a step on each host.  The later steps are short, so many of them end during a
// take.  A take finds no chunk only when the stack is empty.  Then each chunk is with a thread,
// which holds it or passed over it.  So the count of the fresh chunks has a bound, whatever the
// count of the rounds is.
void takes_beside_a_purger_claim_few_chunks(TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [&test] noexcept {
        alloc::ChunkSource source{reserve_case_window()};
        std::size_t const claimed_before = order_of_takes(rest_chunks_of_a_step(test, source)).size();
        plan_decommit(DecommitPlan::hold, kChunkStepBytes);
        auto const claim_beside_the_steps = [&source](alloc::HeapId heap) noexcept {
            auto const take = [&source, heap] noexcept {
                return source.take_dirty_chunk(kNodeZero, alloc::owner_entry_of(heap))
                    .match([](alloc::OwnedChunk taken) noexcept { return taken; },
                           [&source, heap] noexcept {
                               static_cast<void>(fresh_claims.fetch_add_acq_rel(1));
                               return source.start_chunk(source.claim_chunk().expect("the window holds a chunk"),
                                                         alloc::owner_entry_of(heap));
                           });
            };
            wait_for(is_purger_stopped);
            alloc::OwnedChunk const first = take();
            if (first_takes.fetch_add_acq_rel(1) + 1 == kClaimers) is_purger_released.store_release(1);
            core::FixedArray<alloc::OwnedChunk, kHeldChunks> held{first, take(), take(), take()};
            for (std::uint32_t round = 0; round < kClaimRounds; ++round) {
                for (core::Index<kHeldChunks> const place : held.indices()) {
                    source.release_chunk(held.at(place), kNodeZero).expect("a chunk of the case holds no slab");
                    held.set(place, take());
                }
            }
            static_cast<void>(ended_claimers.fetch_add_acq_rel(1));
        };
        ::fixy::thread::run_joined_raw_probe(
            ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, test,
            "the source under test is the state of the case", ::fixy::thread::ThreadOptions{},
            [&claim_beside_the_steps] noexcept { claim_beside_the_steps(alloc::HeapId{1}); },
            [&claim_beside_the_steps] noexcept { claim_beside_the_steps(alloc::HeapId{2}); },
            [&claim_beside_the_steps] noexcept { claim_beside_the_steps(alloc::HeapId{3}); },
            [&claim_beside_the_steps] noexcept { claim_beside_the_steps(alloc::HeapId{4}); },
            [&claim_beside_the_steps] noexcept { claim_beside_the_steps(alloc::HeapId{5}); },
            [&claim_beside_the_steps] noexcept { claim_beside_the_steps(alloc::HeapId{6}); },
            [&claim_beside_the_steps] noexcept { claim_beside_the_steps(alloc::HeapId{7}); },
            [&claim_beside_the_steps] noexcept { claim_beside_the_steps(alloc::HeapId{8}); },
            [&source] noexcept {
                while (ended_claimers.load_acquire() < kClaimers)
                    static_cast<void>(CasePurger::step(source));
            })
            .expect("the host starts the nine threads of the case");
        CRUCIBLE_TEST_ASSERT(test, source.takes_beside_a_step().raw() > 0);
        CRUCIBLE_TEST_ASSERT(test, claimed_before + fresh_claims.load_acquire()
                                       <= kClaimers * (kHeldChunks + alloc::kPurgeBatch + 1));
    });
    require_clean_exit(test, report);
    pass(test, "  takes_beside_a_purger_claim_few_chunks: PASSED\n");
}

// Takes a span whose bytes can all be old, and makes sure that its zeroed form reads zero.  Then it
// writes a stamp to each byte and ends the span.
void take_old_span_and_write_it(TestRunnerCtx const& test, alloc::SpanSource& source, std::size_t bytes) noexcept {
    alloc::UnwrittenSpan taken = source.take_unwritten(on_node_zero(bytes)).expect("the span of the case");
    CRUCIBLE_TEST_ASSERT(test, taken.old_bytes().raw() == bytes);
    alloc::NodeSpan span = std::move(taken).zeroed();
    CRUCIBLE_TEST_ASSERT(test, ::crucible::test::holds_only(span.view(), 0));
    core::fill(span.view(), kStamp);
}

// The first step gives the second half of a span of two steps back.  The kernel loses a part of the
// other half and then gives an error.  From then on each byte of the span counts as old: for a take
// from the node stack, and also after the next flip, when the span has old data in each byte again.
void refused_part_counts_each_byte_as_old(TestRunnerCtx const& test) {
    constexpr std::size_t kTwoSteps = 2 * alloc::kSpanPurgeBytesPerStep.raw();
    fp::ChildReport const report = run_child(test, [&test] noexcept {
        alloc::SpanSource source{
            alloc::reserve_span_registry(core::ElementCount{64}).expect("the host reserves a registry")};
        {
            alloc::NodeSpan span = source.take(on_node_zero(kTwoSteps)).expect("the host maps the span of the case");
            core::fill(span.view(), kStamp);
        }
        CasePurger::flip(source);
        CRUCIBLE_TEST_ASSERT(test, CasePurger::step(source).progress == alloc::PurgeProgress::carried);
        plan_decommit(DecommitPlan::lose_half, kTwoSteps / 2);
        CRUCIBLE_TEST_ASSERT(test, CasePurger::step(source).census.refused_spans.raw() == 1);
        take_old_span_and_write_it(test, source, kTwoSteps);
        CasePurger::flip(source);
        take_old_span_and_write_it(test, source, kTwoSteps);
        CRUCIBLE_TEST_ASSERT(test, source.counts().fresh_maps == 1);
    });
    require_clean_exit(test, report);
    pass(test, "  refused_part_counts_each_byte_as_old: PASSED\n");
}

// After each unmap, another owner takes the room and gives a free span back.  So the take always
// finds a free span and never the room, and it ends after one unmap for each record of the source.
void gives_during_the_loop_do_not_hold_a_take(TestRunnerCtx const& test) {
    // The room holds a span of 2 MiB and none of 128 MiB.
    constexpr core::ByteCount kRoomOfSmallSpan{40 * kMiB};
    fp::ChildReport const report = run_child(test, [&test](fp::ForkedChild const& forked) noexcept {
        static_cast<void>(free_spans<kFreeSpans>(4 * kMiB));
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kRoomOfSmallSpan).is_ok());
        std::uint64_t const unmaps = alloc::process_span_counts().unmaps;
        unmap_plan.store_release(UnmapPlan::refill);
        CRUCIBLE_TEST_ASSERT(test, alloc::mint_node_span(alloc_of_test(), on_node_zero(128 * kMiB)).is_err());
        alloc::SpanCounts const after = alloc::process_span_counts();
        CRUCIBLE_TEST_ASSERT(test, after.built_records == kFreeSpans + 1);
        CRUCIBLE_TEST_ASSERT(test, after.unmaps - unmaps == after.built_records);
    });
    require_clean_exit(test, report);
    pass(test, "  gives_during_the_loop_do_not_hold_a_take: PASSED\n");
}

// Takes and ends spans, each one with the stamp of its thread at the first byte of each unit, and
// gives the count of the spans that it got.  A span that does not read zero or that loses its stamp
// ends the process, and so does a refusal other than out_of_memory.
template <class Take>
[[nodiscard]] std::uint32_t count_whole_takes(Take const& take, std::uint32_t rounds, std::uint8_t stamp) noexcept {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    std::uint32_t served = 0;
    for (std::uint32_t round = 0; round < rounds; ++round) {
        SpanTaken taken = take();
        if (taken.is_err()) {
            CRUCIBLE_TEST_ASSERT(test, taken.err() == core::some(alloc::AllocError::out_of_memory));
            continue;
        }
        ++served;
        alloc::NodeSpan span = std::move(taken).expect("the test above found a span");
        core::View<std::uint8_t> bytes = span.view();
        for (std::size_t offset = 0; offset < bytes.size(); offset += kUnitBytes) {
            CRUCIBLE_TEST_ASSERT(test, *bytes.get(offset).expect("an offset of the span") == 0);
            *bytes.get(offset).expect("an offset of the span") = stamp;
        }
        for (std::size_t offset = 0; offset < bytes.size(); offset += kUnitBytes)
            CRUCIBLE_TEST_ASSERT(test, *bytes.get(offset).expect("an offset of the span") == stamp);
    }
    return served;
}

// The spans of 4 MiB are the free spans that the refused takes unmap.  Two large takes get three
// refusals between them, so one take gets two of them, and it unmaps a free span after the second
// one.  Each large span ends with an unmap of its own, so each unmap past those is one of a free
// span.  An entry of the unit table that two spans share ends the process.
void unmaps_meet_takes_and_gives(TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [&test] noexcept {
        static_cast<void>(free_spans<16>(4 * kMiB));
        std::uint64_t const unmaps = alloc::process_span_counts().unmaps;
        is_large_counted.store_release(1);
        auto const small = [](std::uint8_t stamp) noexcept {
            return [stamp] noexcept {
                return count_whole_takes(
                    [] noexcept { return alloc::mint_node_span(alloc_of_test(), on_node_zero(4 * kMiB)); }, 400, stamp);
            };
        };
        auto const large = [](std::uint8_t stamp) noexcept {
            return [stamp] noexcept {
                return count_whole_takes([] noexcept { return take_interleaved(kLargeSpanBytes); }, 40, stamp);
            };
        };
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const served = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, small(1), small(2),
                                                       small(3), small(4), large(5), large(6))
                                .expect("the host starts the threads of the case");
        std::uint32_t const served_large = served.at(::fixy::index<4>()) + served.at(::fixy::index<5>());
        CRUCIBLE_TEST_ASSERT(test, served.at(::fixy::index<0>()) == 400 && served.at(::fixy::index<1>()) == 400);
        CRUCIBLE_TEST_ASSERT(test, served.at(::fixy::index<2>()) == 400 && served.at(::fixy::index<3>()) == 400);
        CRUCIBLE_TEST_ASSERT(test, served_large != 0);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_span_counts().unmaps > unmaps + served_large);
    });
    require_clean_exit(test, report);
    pass(test, "  unmaps_meet_takes_and_gives: PASSED\n");
}

// The host refuses each mapping and each unmap.  A written span comes back from another thread in the
// second reserve of the first request of the door, after its last search of the stacks.  So the first
// request gives a refusal.  The door then asks a second time for the reason, and it gets that span:
// each byte reads zero.
void second_request_after_a_refusal_reads_zero(TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [&test] noexcept {
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto giver = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                         {
                             Bytes block = try_take<kSpanBytes>().expect("the host gives the block");
                             core::fill(block.view(), kStamp);
                             static_cast<void>(takers_ready.fetch_add_acq_rel(1));
                             wait_for(is_gift_due);
                         }
                         is_gift_given.store_release(1);
                     }).expect("the host starts the thread of the case");
        wait_for(takers_ready);
        alloc::SpanCounts const before = alloc::process_span_counts();
        stated_clock.store_release(kStartOfClock);
        gift_reserve.store_release(2);
        refused_bytes.store_release(8 * kMiB);
        unmap_plan.store_release(UnmapPlan::refuse);
        plant_refusals(0, kEachRequest);
        Bytes block = try_take<kSpanBytes>().expect("the second request gets the span of the other thread");
        remove_plant();
        std::move(giver).join();
        alloc::SpanCounts const after = alloc::process_span_counts();
        CRUCIBLE_TEST_ASSERT(test, clock_reads.load_acquire() == 0 && after.fresh_maps == before.fresh_maps);
        CRUCIBLE_TEST_ASSERT(test, after.stack_takes == before.stack_takes + 1);
        CRUCIBLE_TEST_ASSERT(test, ::crucible::test::holds_only(block.view(), 0));
    });
    require_exit_with_filter(test, report);
    pass(test, "  second_request_after_a_refusal_reads_zero: PASSED\n");
}

}  // namespace

// True when the test runs under qemu-user (test/foundation/CMakeLists.txt sets
// the definition).  qemu-user takes a limit of the address space and ignores
// it, so no request of a limited child fails there.
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

namespace {

// The refusals of a first take, and the cases under a limit of the address space.
void test_limits(TestRunnerCtx const& test) {
    first_take_of_a_slot(test);
    first_take_of_a_span(test);
    if (kIsUnderEmulator) {
        core::report(core::Sink::Err,
                     "each_table_under_a_limit, window_leaves_room, full_window, foreign_blocks_leave_a_quarter, "
                     "last_chunk_ends_inside_a_refill, and each case of a refused span under a limit: SKIPPED "
                     "(qemu-user ignores a limit of the address space, so the window has its full size and no mapping "
                     "is refused)\n");
    } else {
        each_table_under_a_limit(test);
        window_leaves_room(test);
        full_window(test);
        foreign_blocks_leave_a_quarter(test);
        last_chunk_ends_inside_a_refill(test);
        refused_unmap_keeps_each_span(test, 0);
        refused_unmap_keeps_each_span(test, 3);
        pass(test, "  refused_unmap_keeps_each_span: PASSED\n");
        given_span_serves_in_place_of_an_unmap(test);
        step_beside_a_refused_take_holds_one_span(test);
        take_beside_a_refused_unmap_gets_a_kept_span(test);
        refused_takes_take_turns(test);
        stopped_holder_delays_for_the_stated_time(test);
        given_span_ends_the_wait_for_the_turn(test);
        second_request_waits_for_no_turn(test);
        request_past_the_host_waits_for_no_turn(test);
        child_of_a_fork_takes_the_turn(test);
        gives_during_the_loop_do_not_hold_a_take(test);
    }
}

// The takes beside a flip or a step of the purge.
void test_flips(TestRunnerCtx const& test) {
    take_waits_for_the_end_of_a_flip(test);
    stopped_flip_delays_for_the_stated_time(test);
    child_of_a_fork_waits_for_no_flip(test);
    take_with_an_older_span_waits_for_no_flip(test);
    takes_during_a_decommit_get_other_spans(test);
    refused_part_counts_each_byte_as_old(test);
    take_passes_over_the_chunks_of_a_step(test);
    child_takes_the_chunks_of_a_stopped_step(test);
}

// The takes of some threads at the same time, and a full table of the heaps.
void test_threads(TestRunnerCtx const& test) {
    takes_beside_a_purger_claim_few_chunks(test);
    unmaps_meet_takes_and_gives(test);
    second_request_after_a_refusal_reads_zero(test);
    full_heap_table(test);
    release_beside_a_full_heap_table(test);
    threads_share_a_refused_start(test);
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    // The mint of an owner takes an identity, whose first take on a thread
    // claims the slot of the thread and registers a fork hook of the slots.
    // The claim here gives each child that row, so a child counts only the
    // rows of the allocator.
    static_cast<void>(::foundation::current_thread_slot());
    // The refusals of this file are the ones of the span source.  The heap door asks it only when the range of the
    // large blocks is closed, so each child starts with a closed one.
    ::foundation::heap::LargeTesting::close_large_range(test.cap());
    ::crucible::test::TestPart part{};
    if (part.runs("limits")) test_limits(test);
    if (part.runs("flips")) test_flips(test);
    if (part.runs("threads")) test_threads(test);
    part.expect_some();
    pass(test, "test_alloc_take_refusals: PASSED\n");
    return 0;
}
