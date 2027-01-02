// The page source door of foundation/os/PageSource.h.
//
// The reservation: a count of bytes rounds up to whole pages, a reservation
// of a huge page starts at a huge page, a count of zero and a count above a
// cap are refused, and the ranges of a reservation lie inside it.  Spans of 4
// to 128 MiB in a row start on different places of a period of 32 MiB, and no
// mapping holds the gap between two of them.
//
// The calls: a committed range reads zero, a decommit with MADV_DONTNEED
// makes it read zero again, a decommit of a locked range drops its frames
// with MADV_DONTNEED_LOCKED or gives einval, a populate and a collapse change no byte, a
// process that refuses THP gets the base pages of a collapse, a bind to a
// node that the host does not have gives the unknown placement, and on a
// host with two nodes a bind to node 1 puts the first page on node 1, or
// numa_foreign of node 1 counts the page that went to another node.  Two
// neighbour ranges with the two forms of the policy of one node stay two
// mappings.  A grow keeps each byte and the alignment of a huge page, and
// refuses a smaller count and a reservation of two kinds of access.
//
// The closed parts: a read of one faults, and the door of a closed reservation
// changes no access.  In a process that locks its later maps, a part that opens
// takes the frame of a page at its first touch.
//
// The children: a read of a reserved page that no commit opened faults, a
// range of a different reservation ends the process, also of an ended one at
// the address of a new reservation of the same size, a range of the place that
// a grow left ends the process, and a range of a moved reservation ends the
// process under the old name.  A grow whose move the kernel refuses keeps each
// byte.  It unmaps the new place when the place kept its map, and it leaves a map
// that another thread put there.  A refused unmap keeps the range and each byte of
// a reservation whose owner asked for it, and it ends the process at the end of a
// reservation.  An edge of a map whose unmap the kernel refuses goes back with its
// range, and ten thousand such maps in a row leave no address space behind.  The
// question for a commit keeps no map.
//
// The ranges of one call: a decommit of many ranges makes one call, also with a
// lock on a part of a range.  A process that refuses the call takes one call for
// each range, and it asks one time only.  A range past the bytes of one call goes
// back too, and the set of the answer names each refused range and no other one.  One
// range of each of some reservations goes back in one call too, and a range at the
// place of another reservation ends the process.
//
// The offers: an offer of many ranges makes one call, and the kernel takes the
// offered pages in a shortage.  A page that a write reached after the offer keeps its
// bytes, and so does each page of a refused offer.
//
// The census of a test: a census that a test states names the huge units of
// the test, and the door refuses a range of no whole units.
//
// The wipe on fork: a region of MADV_WIPEONFORK keeps its bytes in the
// parent, and a child of fork() reads it as zeros.
//
// The booking: a census reads the units of a span, a booking gives a whole
// span that reads zero, each page of the span has a frame, the census agrees
// with the count of huge pages of the kernel, the booking keeps the placement
// that its bind gave, and the booking leaves the span advised
// MADV_NOHUGEPAGE.  The test reads the Rss, the AnonHugePages and the
// VmFlags of the record of the span in /proc/self/smaps.

#include <foundation/os/PageSource.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/HugePageBroker.h>
#include <fixy/os/Fs.h>
#include <fixy/os/NumaCounters.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/Pages.h>
#include <fixy/os/Process.h>
#include <fixy/os/SpanCensus.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/MemoryPolicyWords.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../door_keys.h"
#include "../filtered_call.h"
#include "../fixy/process_limits.h"
#include "limited_child.h"
#include "offered_pages.h"
#include "smaps_record.h"

namespace {

namespace os = ::foundation::os;
namespace fp = ::fixy::process;
namespace pages = ::fixy::pages;

using ::fixy::ByteCount;
using ::foundation::core::kHugePageBytes;

[[nodiscard]] constexpr ::fixy::InitLoadCtx grant_startup() noexcept {
    return ::fixy::InitLoadCtx{::foundation::effects::testing::init()};
}

constexpr std::size_t kMebibyte = std::size_t{1} << 20;

// The signal of a fault, SIGSEGV.
constexpr int kFaultSignal = 11;

[[nodiscard]] std::size_t host_page_bytes() noexcept {
    return os::read_auxiliary(os::AuxiliaryEntry::page_size).value_or(0);
}

[[nodiscard]] os::RangeStart start_at(std::size_t offset) noexcept {
    return ::fixy::side_as<os::side::RangeStart>(ByteCount{offset});
}

[[nodiscard]] os::Reservation reserve_or_end(ByteCount bytes, os::ReserveAlignment alignment) noexcept {
    return os::reserve(bytes, alignment).expect("the host gives a reservation of some MiB");
}

[[nodiscard]] os::CommittedRange commit_whole(os::Reservation& reservation) noexcept {
    return reservation.commit(reservation.whole()).expect("the host commits the pages of a reservation");
}

// True when each byte of the View reads zero.  Complexity: linear in the
// bytes.
[[nodiscard]] bool reads_zero(::fixy::View<std::uint8_t> bytes) noexcept {
    for (std::uint8_t const byte : bytes) {
        if (byte != 0) return false;
    }
    return true;
}

// Writes value into the byte at the start of each page of the View.
// Complexity: one write for each page.
void write_each_page(::fixy::View<std::uint8_t> bytes, std::uint8_t value) noexcept {
    std::size_t const page = host_page_bytes();
    for (std::size_t offset = 0; offset < bytes.size(); offset += page)
        *bytes.get(offset).expect("an offset below the size lies in the View") = value;
}

// True when the decommit gave the kind.
[[nodiscard]] bool gives_kind(::fixy::Result<os::PurgeKind, os::DecommitRefusal> const& released,
                              os::PurgeKind kind) noexcept {
    return released.is_ok_and([kind](os::PurgeKind const& ran) noexcept { return ran == kind; });
}

// True when the byte at the start of each page of the View holds value.
[[nodiscard]] bool holds_each_page(::fixy::View<std::uint8_t> bytes, std::uint8_t value) noexcept {
    std::size_t const page = host_page_bytes();
    for (std::size_t offset = 0; offset < bytes.size(); offset += page) {
        if (*bytes.get(offset).expect("an offset below the size lies in the View") != value) return false;
    }
    return true;
}

void test_reserve_rounds_to_whole_pages(::fixy::TestRunnerCtx const& test) {
    std::size_t const page = host_page_bytes();
    CRUCIBLE_TEST_ASSERT(test, page != 0);
    os::Reservation reservation = reserve_or_end(ByteCount{3 * page + 1}, os::ReserveAlignment::page);
    CRUCIBLE_TEST_ASSERT(test, reservation.size() == ByteCount{4 * page});
    CRUCIBLE_TEST_ASSERT(test, reservation.page_size() == ByteCount{page});
    CRUCIBLE_TEST_ASSERT(test, reservation.address_of(reservation.whole()) % page == 0);
    ::fixy::check::pass(test, "a reserve rounds its bytes up to whole pages\n");
}

void test_reserve_at_a_huge_page(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end(ByteCount{6 * kMebibyte}, os::ReserveAlignment::huge_page);
    CRUCIBLE_TEST_ASSERT(test, reservation.address_of(reservation.whole()) % kHugePageBytes.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, reservation.size() == ByteCount{6 * kMebibyte});
    ::fixy::check::pass(test, "a reserve of the alignment of a huge page starts at a huge page\n");
}

// The spans of one size that the test of the places reserves, and the spans in
// a row that have different places (the places of spans).
constexpr std::size_t kPlacedSpans = 64;
constexpr std::size_t kSpansApart = 15;
using PlacedSpans = ::fixy::FixedList<os::Reservation, kPlacedSpans>;

[[nodiscard]] PlacedSpans reserve_spans(std::size_t mebibytes) noexcept {
    PlacedSpans spans{};
    for (std::size_t index = 0; index < kPlacedSpans; ++index) {
        static_cast<void>(
            spans.append(reserve_or_end(ByteCount{mebibytes * kMebibyte}, os::ReserveAlignment::span_place))
                .expect("the list has room for each span"));
    }
    return spans;
}

[[nodiscard]] std::uintptr_t start_of(PlacedSpans& spans, std::size_t index) noexcept {
    os::Reservation const& span = *spans.view().get(index).expect("a span of the list");
    return span.address_of(span.whole());
}

// The starts of two spans in a row are different modulo 64 MiB, and each two
// starts of 15 spans in a row modulo 32 MiB, so no copy of up to 16 KiB
// between the starts of two of them meets one way tag (the places of spans).
void test_spans_in_a_row_have_different_places(::fixy::TestRunnerCtx const& test) {
    constexpr ::fixy::FixedArray<std::size_t, 6> kSizes{4, 8, 16, 32, 64, 128};
    constexpr std::size_t kNeighborPeriod = 64 * kMebibyte;
    for (std::size_t const mebibytes : kSizes) {
        PlacedSpans spans = reserve_spans(mebibytes);
        for (std::size_t index = 0; index < kPlacedSpans; ++index) {
            std::uintptr_t const start = start_of(spans, index);
            CRUCIBLE_TEST_ASSERT(test, start % kHugePageBytes.raw() == 0);
            if (index != 0) {
                CRUCIBLE_TEST_ASSERT(test, start_of(spans, index - 1) % kNeighborPeriod != start % kNeighborPeriod);
            }
            for (std::size_t back = 1; back < kSpansApart && back <= index; ++back) {
                CRUCIBLE_TEST_ASSERT(test, start_of(spans, index - back) % os::kSpanPlacePeriod.raw()
                                               != start % os::kSpanPlacePeriod.raw());
            }
        }
    }
    ::fixy::check::pass(test, "spans in a row start at different places\n");
}

// A reservation and a question of any count of bytes move the places of the spans by whole units, so
// each later span starts on a unit of 2 MiB.
void test_places_stay_on_units_after_any_count(::fixy::TestRunnerCtx const& test) {
    constexpr ::fixy::FixedArray<std::size_t, 4> kCounts{1, 3 * 4096, kHugePageBytes.raw() + 1,
                                                         os::kSpanPlacePeriod.raw() - 4096};
    for (std::size_t const count : kCounts) {
        static_cast<void>(os::admits_commit(ByteCount{count}));
        os::Reservation const after_question = reserve_or_end(kHugePageBytes, os::ReserveAlignment::span_place);
        os::Reservation const odd = reserve_or_end(ByteCount{count}, os::ReserveAlignment::span_place);
        os::Reservation const after_reserve = reserve_or_end(kHugePageBytes, os::ReserveAlignment::span_place);
        CRUCIBLE_TEST_ASSERT(test, after_question.address_of(after_question.whole()) % kHugePageBytes.raw() == 0);
        CRUCIBLE_TEST_ASSERT(test, odd.address_of(odd.whole()) % kHugePageBytes.raw() == 0);
        CRUCIBLE_TEST_ASSERT(test, after_reserve.address_of(after_reserve.whole()) % kHugePageBytes.raw() == 0);
    }
    ::fixy::check::pass(test, "each place of a span is a unit of 2 MiB after a reservation of any bytes\n");
}

// The gap between two spans side by side belongs to no mapping, and the bytes
// of the two spans do.  The case holds only that the door gives the room of a
// place back.  It shows nothing about the starts of the spans, which the case
// before it does.  The kernel can put a span elsewhere, such as below a mapping
// of a library, so the test reads the first pair with a gap.
void test_no_mapping_holds_the_gap_of_two_spans(::fixy::TestRunnerCtx const& test) {
    constexpr std::size_t kSpanMebibytes = 32;
    PlacedSpans spans = reserve_spans(kSpanMebibytes);
    for (std::size_t index = 1; index < kPlacedSpans; ++index) {
        std::uintptr_t const upper = start_of(spans, index - 1);
        std::uintptr_t const end_of_lower = start_of(spans, index) + kSpanMebibytes * kMebibyte;
        if (end_of_lower + kHugePageBytes.raw() != upper) continue;
        CRUCIBLE_TEST_ASSERT(test, ::crucible::test::record_of_mapping(test, end_of_lower - 1).is_some());
        CRUCIBLE_TEST_ASSERT(test, ::crucible::test::record_of_mapping(test, end_of_lower).is_none());
        CRUCIBLE_TEST_ASSERT(test, ::crucible::test::record_of_mapping(test, upper - 1).is_none());
        CRUCIBLE_TEST_ASSERT(test, ::crucible::test::record_of_mapping(test, upper).is_some());
        ::fixy::check::pass(test, "no mapping holds the gap of two spans\n");
        return;
    }
    CRUCIBLE_TEST_ASSERT(test, false);
}

void test_reserve_refusals(::fixy::TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, os::reserve(ByteCount{0}, os::ReserveAlignment::page).err().value_or(os::Errno::eio)
                                   == os::Errno::einval);
    CRUCIBLE_TEST_ASSERT(test,
                         os::reserve(ByteCount{2 * kMebibyte}, os::ReserveAlignment::page, os::ReserveCap{kMebibyte})
                                 .err()
                                 .value_or(os::Errno::eio)
                             == os::Errno::enomem);
    CRUCIBLE_TEST_ASSERT(
        test, os::reserve(ByteCount{kMebibyte}, os::ReserveAlignment::page, os::ReserveCap{kMebibyte}).is_ok());
    // A count that no rounding to whole pages holds.
    CRUCIBLE_TEST_ASSERT(
        test, os::reserve(ByteCount{~std::size_t{0}}, os::ReserveAlignment::page).err().value_or(os::Errno::eio)
                  == os::Errno::enomem);
    ::fixy::check::pass(test, "a reserve of zero bytes, past the cap or past the address space is refused\n");
}

void test_ranges_lie_inside(::fixy::TestRunnerCtx const& test) {
    std::size_t const page = host_page_bytes();
    os::Reservation reservation = reserve_or_end(ByteCount{8 * page}, os::ReserveAlignment::page);
    CRUCIBLE_TEST_ASSERT(test, reservation.range(start_at(page), ByteCount{2 * page}).is_some());
    CRUCIBLE_TEST_ASSERT(test, reservation.range(start_at(6 * page), ByteCount{2 * page}).is_some());
    CRUCIBLE_TEST_ASSERT(test, reservation.range(start_at(7 * page), ByteCount{2 * page}).is_none());
    CRUCIBLE_TEST_ASSERT(test, reservation.range(start_at(1), ByteCount{page}).is_none());
    CRUCIBLE_TEST_ASSERT(test, reservation.range(start_at(0), ByteCount{page + 1}).is_none());
    CRUCIBLE_TEST_ASSERT(test, reservation.range(start_at(0), ByteCount{0}).is_none());
    CRUCIBLE_TEST_ASSERT(test, reservation.range(start_at(9 * page), ByteCount{page}).is_none());
    CRUCIBLE_TEST_ASSERT(test, reservation.whole().size() == ByteCount{8 * page});
    os::ReservedRange const part =
        reservation.range(start_at(3 * page), ByteCount{page}).expect("a page inside the reservation is a range");
    os::RangeStart const part_start = part.start();
    CRUCIBLE_TEST_ASSERT(test, part_start.value() == ByteCount{3 * page});
    CRUCIBLE_TEST_ASSERT(test, reservation.address_of(part) == reservation.address_of(reservation.whole()) + 3 * page);
    ::fixy::check::pass(test, "a range of whole pages inside the reservation is a range, and each other part is not\n");
}

void test_commit_and_decommit(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
    os::CommittedRange const committed = commit_whole(reservation);
    ::fixy::View<std::uint8_t> const bytes = reservation.bytes_of(committed);
    CRUCIBLE_TEST_ASSERT(test, bytes.size() == kMebibyte);
    CRUCIBLE_TEST_ASSERT(test, reads_zero(bytes));
    write_each_page(bytes, 0x5a);
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(bytes, 0x5a));
    CRUCIBLE_TEST_ASSERT(
        test, gives_kind(reservation.decommit(committed, os::PurgeKind::dont_need), os::PurgeKind::dont_need));
    ::fixy::View<std::uint8_t> const purged = reservation.bytes_of(committed);
    CRUCIBLE_TEST_ASSERT(test, reads_zero(purged));
    write_each_page(purged, 0x3c);
    // The floor of the base is 5.6, and MADV_FREE came in 4.5.
    CRUCIBLE_TEST_ASSERT(
        test, gives_kind(reservation.decommit(committed, os::PurgeKind::lazy_free), os::PurgeKind::lazy_free));
    ::fixy::check::pass(test, "a committed range reads zero, and reads zero again after MADV_DONTNEED\n");
}

// A lock of the pages makes the kernel refuse MADV_DONTNEED with einval, as
// for each range after mlockall(MCL_FUTURE).  On a kernel with
// MADV_DONTNEED_LOCKED the decommit drops the frames with it, and the range
// reads zero again.  On an older kernel the decommit gives the refusal with
// einval, and the range keeps its bytes.  The process does not end on either
// kernel.  The lock of one page fits below the default RLIMIT_MEMLOCK.
//
// qemu user mode answers each advice that it does not know with success, and it
// gives none of them to the kernel.  MADV_DONTNEED_LOCKED is such an advice, so
// under the emulator the decommit reports it, and the range keeps its bytes.
// Then the test prints one skip line.
void test_decommit_of_a_locked_range(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end(ByteCount{host_page_bytes()}, os::ReserveAlignment::page);
    os::CommittedRange const committed = commit_whole(reservation);
    ::fixy::View<std::uint8_t> const bytes = reservation.bytes_of(committed);
    write_each_page(bytes, 0x6b);
    pages::PageRange const range = pages::storage_of(bytes);
    pages::lock_pages(grant_startup(), crucible::test::door_key_v<crucible::test::DoorCall::mlock>, range)
        .expect("a lock of one page fits below the limit");
    ::fixy::Result<os::PurgeKind, os::DecommitRefusal> const released =
        reservation.decommit(committed, os::PurgeKind::dont_need);
    bool const has_locked_advice =
        os::judge_flag(os::KernelFlag::advise_dont_need_locked, os::running_kernel()) == os::FlagVerdict::admitted;
    if (has_locked_advice) {
        CRUCIBLE_TEST_ASSERT(test, gives_kind(released, os::PurgeKind::dont_need_locked));
        bool const is_emulated =
            CRUCIBLE_TEST_UNDER_EMULATOR != 0 && holds_each_page(reservation.bytes_of(committed), 0x6b);
        if (is_emulated) {
            ::fixy::report(::fixy::Sink::Out,
                           "[skipped] qemu-user answers MADV_DONTNEED_LOCKED with success and drops no frame\n");
        } else {
            CRUCIBLE_TEST_ASSERT(test, reads_zero(reservation.bytes_of(committed)));
        }
    } else {
        CRUCIBLE_TEST_ASSERT(test, released.err().is_some_and([](os::DecommitRefusal const& refusal) noexcept {
            return refusal.error == os::Errno::einval;
        }));
        CRUCIBLE_TEST_ASSERT(test, holds_each_page(reservation.bytes_of(committed), 0x6b));
    }
    pages::unlock_pages(grant_startup(), crucible::test::door_key_v<crucible::test::DoorCall::munlock>, range)
        .expect("the unlock of the locked page works");
    ::fixy::check::pass(test, "a decommit of a locked range drops its frames or gives einval, and the process runs\n");
}

// The step after a refused MADV_DONTNEED on a kernel with
// MADV_DONTNEED_LOCKED: only einval takes the second advice.  The proof is
// minted for Linux 5.18, so the arms run on each host.  An older release
// makes no proof, so the decommit there gives the refusal with no step.
void test_step_after_a_refused_decommit(::fixy::TestRunnerCtx const& test) {
    using os::KernelFlag;
    using os::KernelVersion;
    os::FlagAdmitted<KernelFlag::advise_dont_need_locked> const locked =
        os::mint_flag_admitted<KernelFlag::advise_dont_need_locked>(KernelVersion{5, 18, 0})
            .expect("Linux 5.18 has MADV_DONTNEED_LOCKED");
    CRUCIBLE_TEST_ASSERT(test, os::step_with_locked_advice(os::Errno::einval, locked)
                                   == os::DecommitStep::take_locked_advice);
    CRUCIBLE_TEST_ASSERT(test,
                         os::step_with_locked_advice(os::Errno::enomem, locked) == os::DecommitStep::give_refusal);
    CRUCIBLE_TEST_ASSERT(test,
                         os::step_with_locked_advice(os::Errno::eagain, locked) == os::DecommitStep::give_refusal);
    CRUCIBLE_TEST_ASSERT(
        test, os::mint_flag_admitted<KernelFlag::advise_dont_need_locked>(KernelVersion{5, 17, 15}).is_none());
    ::fixy::check::pass(test, "only einval on a kernel with MADV_DONTNEED_LOCKED takes the second advice\n");
}

// An einval of MADV_POPULATE_WRITE on a kernel with the advice refuses the
// range.  An older release makes no proof, so the einval there names the old
// kernel, and the populate takes its fallback.
void test_meaning_of_a_populate_einval(::fixy::TestRunnerCtx const& test) {
    using os::KernelFlag;
    using os::KernelVersion;
    os::FlagAdmitted<KernelFlag::advise_populate_write> const populate =
        os::mint_flag_admitted<KernelFlag::advise_populate_write>(KernelVersion{5, 14, 0})
            .expect("Linux 5.14 has MADV_POPULATE_WRITE");
    CRUCIBLE_TEST_ASSERT(test, os::einval_with_populate(populate) == os::PopulateEinval::refuses_the_range);
    CRUCIBLE_TEST_ASSERT(test,
                         os::mint_flag_admitted<KernelFlag::advise_populate_write>(KernelVersion{5, 13, 19}).is_none());
    ::fixy::check::pass(test, "an einval of a populate on a kernel with the advice refuses the range\n");
}

void test_populate_changes_no_byte(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
    os::CommittedRange const committed = commit_whole(reservation);
    *reservation.bytes_of(committed).get(0).expect("the first byte lies in the range") = 0x11;
    ::fixy::Result<os::PopulateKind, os::Errno> const answer = reservation.populate(committed);
    CRUCIBLE_TEST_ASSERT(test, answer.is_ok_and([](os::PopulateKind kind) noexcept {
        return kind != os::PopulateKind::deferred;
    }) && "the kernel refused a populate of a range that the process can write");
    ::fixy::View<std::uint8_t> const bytes = reservation.bytes_of(committed);
    CRUCIBLE_TEST_ASSERT(test, *bytes.get(0).expect("the first byte lies in the range") == 0x11);
    CRUCIBLE_TEST_ASSERT(test, *bytes.get(kMebibyte - 1).expect("the last byte lies in the range") == 0);
    ::fixy::check::pass(test, "a populate faults in the pages and changes no byte\n");
}

// The populate of the kernel alone changes no byte either.  The host runs a
// kernel of 5.14 or later, so the kernel populates.  A kernel below 5.14
// gives deferred and writes no page.
void test_populate_by_kernel_changes_no_byte(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
    os::CommittedRange const committed = commit_whole(reservation);
    *reservation.bytes_of(committed).get(0).expect("the first byte lies in the range") = 0x22;
    ::fixy::Result<os::PopulateKind, os::Errno> const answer = reservation.populate_by_kernel(committed);
    CRUCIBLE_TEST_ASSERT(test, answer.is_ok_and([](os::PopulateKind kind) noexcept {
        return kind != os::PopulateKind::touched;
    }) && "the kernel refused a populate of a range that the process can write");
    ::fixy::View<std::uint8_t> const bytes = reservation.bytes_of(committed);
    CRUCIBLE_TEST_ASSERT(test, *bytes.get(0).expect("the first byte lies in the range") == 0x22);
    CRUCIBLE_TEST_ASSERT(test, *bytes.get(kMebibyte - 1).expect("the last byte lies in the range") == 0);
    ::fixy::check::pass(test, "a populate of the kernel faults in the pages, touches none, and changes no byte\n");
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[make-read]: the test takes the write access of a committed range away, and it locks the later maps of a child")
#include <sys/mman.h>

namespace {

// Gives the bytes of the range read access only, with mprotect, or gives
// false.
[[nodiscard]] bool make_read_only(::fixy::View<std::uint8_t> bytes) noexcept {
    std::uint8_t* const first = __builtin_addressof(*bytes.get(0).expect("a committed range holds a byte"));
    return ::mprotect(first, bytes.size(), PROT_READ) == 0;
}

// Makes the kernel lock each later map of the process, or gives false.
[[nodiscard]] bool lock_later_maps() noexcept { return ::mlockall(MCL_FUTURE) == 0; }

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// A populate of the kernel that the kernel refuses gives the Errno, not the
// answer of the kernel floor.  A kernel of 5.14 or later refuses
// MADV_POPULATE_WRITE of a range that the process cannot write with einval.
// An older kernel does not know the advice, so it gives deferred.  qemu user
// mode takes the advice and faults in no page, so the test reads no answer
// under the emulator.
void test_refused_populate_gives_its_errno(::fixy::TestRunnerCtx const& test) {
    if constexpr (CRUCIBLE_TEST_UNDER_EMULATOR != 0) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] qemu-user takes MADV_POPULATE_WRITE and faults in no page\n");
        return;
    }
    os::Reservation reservation = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
    os::CommittedRange const committed = commit_whole(reservation);
    CRUCIBLE_TEST_ASSERT(test, make_read_only(reservation.bytes_of(committed)));
    ::fixy::Result<os::PopulateKind, os::Errno> const answer = reservation.populate_by_kernel(committed);
    constexpr os::KernelVersion kFirstPopulateKernel{.major = 5, .minor = 14, .patch = 0};
    bool const knows_the_advice = !(os::running_kernel() < kFirstPopulateKernel);
    bool const is_right_answer = answer.match(
        [knows_the_advice](os::PopulateKind kind) noexcept {
            return !knows_the_advice && kind == os::PopulateKind::deferred;
        },
        [knows_the_advice](os::Errno refusal) noexcept { return knows_the_advice && refusal == os::Errno::einval; });
    CRUCIBLE_TEST_ASSERT(test, is_right_answer && "a refused populate gave the answer of the kernel floor");
    ::fixy::check::pass(test, "a populate that the kernel refuses gives its Errno, and only an old kernel defers\n");
}

// The populate that touches below 5.14 gives the einval of a kernel that
// knows the advice too, and touches no page.  A touch of a range that the
// process cannot write would end the process by SIGSEGV, so the test runs
// the populate in a child, and the child ends with the text of the answer.
void test_refused_populate_touches_no_page(::fixy::TestRunnerCtx const& test) {
    if constexpr (CRUCIBLE_TEST_UNDER_EMULATOR != 0) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] qemu-user refuses no populate, so none falls back to a touch\n");
        return;
    }
    if (os::judge_flag(os::KernelFlag::advise_populate_write, os::running_kernel()) != os::FlagVerdict::admitted) {
        return;
    }
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            os::Reservation reservation = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
            os::CommittedRange const committed = commit_whole(reservation);
            if (!make_read_only(reservation.bytes_of(committed))) ::fixy::fatal("the kernel refused the protect");
            bool const is_einval = reservation.populate(committed).is_err_and(
                [](os::Errno refusal) noexcept { return refusal == os::Errno::einval; });
            if (is_einval) ::fixy::fatal("the populate gave einval");
            ::fixy::fatal("the populate gave another answer");
        },
        ::fixy::TextView{"the populate gave einval"});
    ::fixy::check::pass(test, "a populate of a range that the process cannot write gives einval and touches no page\n");
}

// A part of a committed range gives the bytes at its start, and a part that
// is not whole pages, is empty, or passes the range gives none.
void test_part_of_a_committed_range(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
    std::size_t const page = reservation.page_size().raw();
    os::CommittedRange const outer =
        reservation.commit(reservation.range(start_at(page), ByteCount{4 * page}).expect("four pages are a range"))
            .expect("the host commits four pages");
    os::CommittedRange const part =
        reservation.part_of(outer, start_at(2 * page), ByteCount{2 * page}).expect("the last two pages are a part");
    os::RangeStart const part_start = part.start();
    CRUCIBLE_TEST_ASSERT(test, part_start.value().raw() == 2 * page && part.size().raw() == 2 * page);
    *reservation.bytes_of(part).get(0).expect("the first byte lies in the part") = 0x33;
    CRUCIBLE_TEST_ASSERT(test, *reservation.bytes_of(outer).get(page).expect("the byte lies in the range") == 0x33);
    CRUCIBLE_TEST_ASSERT(test, reservation.part_of(outer, start_at(0), ByteCount{page}).is_none());
    CRUCIBLE_TEST_ASSERT(test, reservation.part_of(outer, start_at(4 * page), ByteCount{2 * page}).is_none());
    CRUCIBLE_TEST_ASSERT(test, reservation.part_of(outer, start_at(kMebibyte), ByteCount{page}).is_none());
    CRUCIBLE_TEST_ASSERT(test, reservation.part_of(outer, start_at(page), ByteCount{0}).is_none());
    CRUCIBLE_TEST_ASSERT(test, reservation.part_of(outer, start_at(page), ByteCount{page + 1}).is_none());
    ::fixy::check::pass(test, "a part of a committed range lies inside it, in whole pages\n");
}

void test_huge_pages_change_no_byte(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end(ByteCount{4 * kMebibyte}, os::ReserveAlignment::huge_page);
    os::HugePageAdvice const advice = reservation.advise_huge(reservation.whole(), os::Placement::unknown());
    CRUCIBLE_TEST_ASSERT(test, advice == os::HugePageAdvice::advised || advice == os::HugePageAdvice::refused);
    os::CommittedRange const committed = commit_whole(reservation);
    write_each_page(reservation.bytes_of(committed), 0x77);
    os::PageKind const kind = reservation.collapse(committed);
    CRUCIBLE_TEST_ASSERT(test, kind == os::PageKind::huge || kind == os::PageKind::base);
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(reservation.bytes_of(committed), 0x77));
    // A range of one page holds no whole huge page, so it gets the base
    // pages with no call.
    os::CommittedRange const one_page =
        reservation.commit(reservation.range(start_at(0), reservation.page_size()).expect("the first page is a range"))
            .expect("a committed page commits again");
    CRUCIBLE_TEST_ASSERT(test, reservation.collapse(one_page) == os::PageKind::base);
    ::fixy::check::pass(test, "the huge page advice and a collapse change no byte\n");
}

// A process that refuses THP gets einval for each collapse, and the door
// then gives the base pages, the fallback of a kernel below 6.1.  qemu user mode
// refuses the THP options of prctl with einval, so the case does not run there.
void test_refused_collapse_gives_base_pages(::fixy::TestRunnerCtx const& test) {
    ::fixy::Result<pages::ThpSetting, os::Errno> exchanged = pages::exchange_thp_setting(
        grant_startup(), crucible::test::door_key_v<crucible::test::DoorCall::prctl>, pages::ThpSetting::refused);
    if (CRUCIBLE_TEST_UNDER_EMULATOR != 0 && exchanged.is_err()) {
        CRUCIBLE_TEST_ASSERT(test, std::move(exchanged).err() == ::fixy::some(os::Errno::einval));
        ::fixy::report(::fixy::Sink::Out, "[skipped] qemu-user refuses the THP options of prctl\n");
        return;
    }
    pages::ThpSetting const first = std::move(exchanged).expect("the process refuses THP");
    os::Reservation reservation = reserve_or_end(ByteCount{4 * kMebibyte}, os::ReserveAlignment::huge_page);
    os::CommittedRange const committed = commit_whole(reservation);
    write_each_page(reservation.bytes_of(committed), 0x42);
    CRUCIBLE_TEST_ASSERT(test, reservation.collapse(committed) == os::PageKind::base);
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(reservation.bytes_of(committed), 0x42));
    static_cast<void>(
        pages::exchange_thp_setting(grant_startup(), crucible::test::door_key_v<crucible::test::DoorCall::prctl>, first)
            .expect("the process puts back its THP setting"));
    ::fixy::check::pass(test, "a refused collapse gives the base pages\n");
}

void test_bind_falls_back(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end(ByteCount{2 * kMebibyte}, os::ReserveAlignment::page);
    os::ReservedRange const whole = reservation.whole();
    CRUCIBLE_TEST_ASSERT(test, reservation.bind(whole, os::Placement::unknown()) == os::Placement::unknown());
    // No host of the tree has node 62 or node 200, so the kernel refuses each
    // of them.  The bit of node 200 is in the fourth word of the mask.
    CRUCIBLE_TEST_ASSERT(test, reservation.bind(whole, os::Placement::on_node(os::NumaNodeId::constant<62>()))
                                   == os::Placement::unknown());
    CRUCIBLE_TEST_ASSERT(test, reservation.bind(whole, os::Placement::on_node(os::NumaNodeId::constant<200>()))
                                   == os::Placement::unknown());
    // Node 0 is on each host.  A kernel with no NUMA, as qemu user mode can
    // be, refuses each bind, and the door then gives the unknown placement.
    os::Placement const first = os::Placement::on_node(os::NumaNodeId::constant<0>());
    os::Placement const got = reservation.bind(whole, first);
    CRUCIBLE_TEST_ASSERT(test, got == first || got == os::Placement::unknown());
    ::fixy::check::pass(test, "a bind to a node that the host does not have keeps the policy of the thread\n");
}

// The counters of node 1 (fixy/os/NumaCounters.h).
[[nodiscard]] ::fixy::Option<::fixy::numa::NodeAllocationCounters>
counters_of_node_one(::fixy::TestRunnerCtx const& test) noexcept {
    return ::fixy::numa::read_allocation_counters(test, ::fixy::NumaNodeId::constant<1>()).ok();
}

// The growth of numa_hit and numa_foreign of node 1 over the write of a range.
struct NodeOneGrowth {
    std::uint64_t hit = 0;
    std::uint64_t foreign = 0;
};

// What the bind case saw: the node of the first page, the count of the pages
// of the write, and the growth of the counters of node 1, which has no value
// when a read of the counters failed.  A node has no default, so the node
// starts at node 0, and each observation names its node.
struct FirstPageSeen {
    os::NumaNodeId node = os::NumaNodeId::constant<0>();
    std::uint64_t pages = 0;
    ::fixy::Option<NodeOneGrowth> growth{};
};

// The verdict on the first page of a range that a bind sent to node 1.
enum class FirstPageVerdict : std::uint8_t {
    // The first page is on node 1.
    on_node_one,
    // The first page is on another node, and numa_foreign of node 1 counts a
    // page that went to another node.
    fell_back,
    // The first page is on another node, and numa_foreign of node 1 counts no
    // such page.
    misplaced,
    // The first page is on another node, and the counters of node 1 did not
    // count the pages of the write, as a kernel with vm.numa_stat at 0 does.
    uncounted,
};

// Each page of the write counts in numa_hit or numa_foreign of node 1.  So a
// first page off node 1 is a fallback of the kernel only when numa_foreign
// grew.
[[nodiscard]] FirstPageVerdict judge_first_page(FirstPageSeen const& seen) noexcept {
    if (seen.node == os::NumaNodeId::constant<1>()) return FirstPageVerdict::on_node_one;
    return seen.growth.match(
        [&seen](NodeOneGrowth const& growth) noexcept {
            if (growth.hit + growth.foreign < seen.pages) return FirstPageVerdict::uncounted;
            return growth.foreign != 0 ? FirstPageVerdict::fell_back : FirstPageVerdict::misplaced;
        },
        []() noexcept { return FirstPageVerdict::uncounted; });
}

// The verdict through planted observations: a first page off node 1 passes
// only with a counted fallback.  The second observation is the one that the
// old case refused at its assert of node 1: the page on node 0, and
// numa_foreign of node 1 one higher.
void test_first_page_verdict(::fixy::TestRunnerCtx const& test) {
    constexpr std::uint64_t kPages = 512;
    ::fixy::Option<NodeOneGrowth> const counted_fallback =
        ::fixy::Option<NodeOneGrowth>::some(NodeOneGrowth{.hit = kPages - 1, .foreign = 1});
    ::fixy::Option<NodeOneGrowth> const no_fallback =
        ::fixy::Option<NodeOneGrowth>::some(NodeOneGrowth{.hit = kPages, .foreign = 0});
    ::fixy::Option<NodeOneGrowth> const nothing_counted = ::fixy::Option<NodeOneGrowth>::some(NodeOneGrowth{});
    CRUCIBLE_TEST_ASSERT(test, judge_first_page({.node = os::NumaNodeId::constant<1>(), .pages = kPages})
                                   == FirstPageVerdict::on_node_one);
    CRUCIBLE_TEST_ASSERT(
        test, judge_first_page({.node = os::NumaNodeId::constant<0>(), .pages = kPages, .growth = counted_fallback})
                  == FirstPageVerdict::fell_back);
    CRUCIBLE_TEST_ASSERT(
        test, judge_first_page({.node = os::NumaNodeId::constant<0>(), .pages = kPages, .growth = no_fallback})
                  == FirstPageVerdict::misplaced);
    CRUCIBLE_TEST_ASSERT(
        test, judge_first_page({.node = os::NumaNodeId::constant<0>(), .pages = kPages, .growth = nothing_counted})
                  == FirstPageVerdict::uncounted);
    CRUCIBLE_TEST_ASSERT(test, judge_first_page({.node = os::NumaNodeId::constant<0>(), .pages = kPages})
                                   == FirstPageVerdict::uncounted);
    ::fixy::check::pass(test, "the first page off node 1 passes only with a counted fallback\n");
}

// The exit code of a child on a host that refuses a filter of its system calls.
constexpr std::uint8_t kNoFilter = 4;

// The kind of the policy that the kernel holds for a new range after its bind to
// node 0, or none when the kernel refuses the bind or the read.
[[nodiscard]] ::fixy::Option<::fixy::numa::RangePolicyKind>
kind_after_bind_to_one_node(::fixy::TestRunnerCtx const& test) {
    os::NumaNodeId const node = os::NumaNodeId::constant<0>();
    os::Reservation reservation = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
    os::Placement const wanted = os::Placement::on_node(node);
    if (reservation.bind(reservation.whole(), wanted) != wanted) return ::fixy::none;
    os::CommittedRange const committed = commit_whole(reservation);
    return ::fixy::numa::read_range_memory_policy(test, reservation.bytes_of(committed))
        .match(
            [&test, node](::fixy::numa::RangeMemoryPolicy policy) noexcept {
                CRUCIBLE_TEST_ASSERT(test, policy.nodes == ::fixy::numa_node_set_of(node));
                return ::fixy::some(policy.kind);
            },
            [](::fixy::numa::RangePolicyRefusal) noexcept {
                return ::fixy::Option<::fixy::numa::RangePolicyKind>{::fixy::none};
            });
}

// The filter of a child that refuses the first word of a bind to one node with the error.
[[nodiscard]] bool refuse_preferred_many(os::Errno error) noexcept {
    return ::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::mbind,
                                          .argument = ::crucible::test::CallArgument::third,
                                          .mask = ~std::uint32_t{os::kMemoryPolicyStaticNodes},
                                          .value = std::uint32_t{os::kMemoryPolicyPreferredMany},
                                          .error = ::fixy::some(error)});
}

// A range that binds to one node holds the policy preferred_many, which takes a page of
// another node only when its node gives none.  A kernel before 5.15 answers einval for that
// word, and the range then holds the policy preferred.  Each other error ends the bind with no
// second call, so the placement is unknown.
void test_bind_of_one_node_keeps_to_it(::fixy::TestRunnerCtx const& test) {
    using ::fixy::numa::RangePolicyKind;
    ::fixy::Option<RangePolicyKind> const kind = kind_after_bind_to_one_node(test);
    if (kind.is_none()) {
        ::fixy::check::pass(test, "  [skipped] the kernel refuses a bind or its read\n");
        return;
    }
    bool const has_word =
        os::judge_flag(os::KernelFlag::memory_policy_preferred_many, os::running_kernel()) == os::FlagVerdict::admitted;
    CRUCIBLE_TEST_ASSERT(test,
                         kind == ::fixy::some(has_word ? RangePolicyKind::preferred_many : RangePolicyKind::preferred));
    for (os::Errno const error : ::fixy::FixedArray<os::Errno, 2>{os::Errno::einval, os::Errno::eperm}) {
        fp::Child child = fp::spawn_child(test, [test, error] noexcept {
                              if (!refuse_preferred_many(error)) fp::exit_now(test, kNoFilter);
                              ::fixy::Option<RangePolicyKind> const found = kind_after_bind_to_one_node(test);
                              CRUCIBLE_TEST_ASSERT(test, error == os::Errno::einval
                                                             ? found == ::fixy::some(RangePolicyKind::preferred)
                                                             : found.is_none());
                          }).expect("the test starts a child");
        fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
        if (report.is_exit_with(kNoFilter)) {
            ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
            return;
        }
        ::crucible::test::require_clean_exit(test, report);
    }
    ::fixy::check::pass(test, "a bind to one node keeps to it, and an earlier kernel gets its own word\n");
}

// The kind of the policy that the kernel holds for the bytes, or none when it refuses the read.
[[nodiscard]] ::fixy::Option<::fixy::numa::RangePolicyKind> policy_kind_of(::fixy::TestRunnerCtx const& test,
                                                                           ::fixy::View<std::uint8_t> bytes) noexcept {
    return ::fixy::numa::read_range_memory_policy(test, bytes)
        .ok()
        .map([](::fixy::numa::RangeMemoryPolicy policy) noexcept { return policy.kind; });
}

// The policy of a range of base pages that binds to one node, on the kernel that runs.
[[nodiscard]] ::fixy::numa::RangePolicyKind kind_for_base_pages() noexcept {
    using ::fixy::numa::RangePolicyKind;
    return os::judge_flag(os::KernelFlag::memory_policy_preferred_many, os::running_kernel())
                == os::FlagVerdict::admitted
             ? RangePolicyKind::preferred_many
             : RangePolicyKind::preferred;
}

// The advice for huge pages gives a range on one node the policy preferred, with which the kernel
// takes no huge page of another node.  A bind after the advice gives the policy of base pages
// back.  A range with the placement of its first touch keeps its policy, which takes huge pages
// of the near node alone too.
void test_advice_gives_the_policy_of_huge_pages(::fixy::TestRunnerCtx const& test) {
    using ::fixy::numa::RangePolicyKind;
    os::Placement const node_zero = os::Placement::on_node(os::NumaNodeId::constant<0>());
    os::Placement const first_touch = os::Placement::first_touch();
    os::Reservation reservation = reserve_or_end(kHugePageBytes, os::ReserveAlignment::huge_page);
    os::ReservedRange const whole = reservation.whole();
    os::CommittedRange const committed = commit_whole(reservation);
    if (reservation.bind(whole, node_zero) != node_zero
        || policy_kind_of(test, reservation.bytes_of(committed)).is_none()) {
        ::fixy::check::pass(test, "  [skipped] the kernel refuses a bind or its read\n");
        return;
    }
    static_cast<void>(reservation.advise_huge(whole, node_zero));
    CRUCIBLE_TEST_ASSERT(test, policy_kind_of(test, reservation.bytes_of(committed))
                                   == ::fixy::some(RangePolicyKind::preferred));
    CRUCIBLE_TEST_ASSERT(test, reservation.bind(whole, node_zero) == node_zero);
    CRUCIBLE_TEST_ASSERT(test,
                         policy_kind_of(test, reservation.bytes_of(committed)) == ::fixy::some(kind_for_base_pages()));
    CRUCIBLE_TEST_ASSERT(test, reservation.bind(whole, first_touch) == first_touch);
    static_cast<void>(reservation.advise_huge(whole, first_touch));
    CRUCIBLE_TEST_ASSERT(test, policy_kind_of(test, reservation.bytes_of(committed))
                                   == ::fixy::some(RangePolicyKind::first_touch));
    ::fixy::check::pass(test, "the advice for huge pages gives a range on one node the policy of huge pages\n");
}

// take_huge_units writes one zero into each unit of its range and into no byte past it.  Then the range
// has the advice and the policy of base pages again, so no later fault of it waits for a compaction.  Each
// byte of the range still reads zero.
void test_huge_units_get_their_first_page(::fixy::TestRunnerCtx const& test) {
    os::Placement const node_zero = os::Placement::on_node(os::NumaNodeId::constant<0>());
    os::Reservation reservation = reserve_or_end(ByteCount{3 * kHugePageBytes.raw()}, os::ReserveAlignment::huge_page);
    os::CommittedRange const whole = commit_whole(reservation);
    auto const has_page_at = [&reservation, &whole](ByteCount start) noexcept {
        os::CommittedRange const unit = reservation.part_of(whole, os::RangeStart{start}, kHugePageBytes)
                                            .expect("the reservation holds three units");
        return reservation.node_of_first_page(unit).is_ok();
    };
    os::CommittedRange const asked =
        reservation.part_of(whole, os::RangeStart{ByteCount{std::size_t{0}}}, ByteCount{2 * kHugePageBytes.raw()})
            .expect("the reservation holds three units");
    bool const has_policies = reservation.bind(whole.reserved(), node_zero) == node_zero
                           && policy_kind_of(test, reservation.bytes_of(whole)).is_some();
    os::Placement const placed = reservation.take_huge_units(test.cap().block, asked, node_zero);
    CRUCIBLE_TEST_ASSERT(test, has_page_at(ByteCount{std::size_t{0}}) && has_page_at(kHugePageBytes));
    CRUCIBLE_TEST_ASSERT(test, !has_page_at(ByteCount{2 * kHugePageBytes.raw()}));
    CRUCIBLE_TEST_ASSERT(test, ::crucible::test::advice_of_mapping(test, reservation.address_of(asked.reserved()))
                                   == ::crucible::test::MappingAdvice::no_huge);
    if (has_policies) {
        CRUCIBLE_TEST_ASSERT(test, placed == node_zero);
        CRUCIBLE_TEST_ASSERT(test,
                             policy_kind_of(test, reservation.bytes_of(asked)) == ::fixy::some(kind_for_base_pages()));
    }
    for (std::uint8_t const byte : reservation.bytes_of(asked))
        CRUCIBLE_TEST_ASSERT(test, byte == 0);
    ::fixy::check::pass(test, "each unit of a range gets its first page, and the range then takes base pages\n");
}

// Two neighbour ranges of 1 MiB with the forms.  They are one mapping for one form, and two mappings for two forms.  Each
// of the two has the kind on node 0.  False when the kernel refuses a bind.
[[nodiscard]] bool keeps_forms_apart(::fixy::TestRunnerCtx const& test, os::NodePolicyForm low, os::NodePolicyForm high,
                                     ::fixy::numa::RangePolicyKind kind) noexcept {
    os::NumaNodeId const node = os::NumaNodeId::constant<0>();
    os::Reservation reservation = reserve_or_end(ByteCount{4 * kMebibyte}, os::ReserveAlignment::huge_page);
    auto const range_at = [&reservation](std::size_t start) noexcept {
        return reservation.range(start_at(start), ByteCount{kMebibyte}).expect("a part of the reservation is a range");
    };
    os::ReservedRange const first = range_at(kMebibyte);
    os::ReservedRange const second = range_at(2 * kMebibyte);
    if (!reservation.bind_to_node(first, node, low) || !reservation.bind_to_node(second, node, high)) return false;
    os::CommittedRange const whole = commit_whole(reservation);
    for (std::size_t const start : ::fixy::FixedArray<std::size_t, 2>{kMebibyte, 2 * kMebibyte}) {
        os::CommittedRange const part =
            reservation.part_of(whole, start_at(start), ByteCount{kMebibyte}).expect("the whole range holds the part");
        ::fixy::numa::RangeMemoryPolicy const policy =
            ::fixy::numa::read_range_memory_policy(test, reservation.bytes_of(part))
                .expect("the kernel gives a policy");
        CRUCIBLE_TEST_ASSERT(test, policy.kind == kind && policy.nodes == ::fixy::numa_node_set_of(node));
    }
    std::uint64_t const middle = reservation.address_of(second);
    ::crucible::test::MappingRange const range =
        ::crucible::test::record_of_mapping(test, middle).expect("a mapping holds the address").range;
    std::uint64_t const start = low == high ? middle - kMebibyte : middle;
    CRUCIBLE_TEST_ASSERT(test, range.first == start && range.end == middle + kMebibyte);
    return true;
}

// The two forms of the policy of one node give one kind, and only ranges of one form become one mapping.  So do the two
// forms of the earlier word, which the door takes on a kernel before 5.15.
void test_forms_of_a_policy(::fixy::TestRunnerCtx const& test) {
    using os::NodePolicyForm;
    using ::fixy::numa::RangePolicyKind;
    if (kind_after_bind_to_one_node(test) != ::fixy::some(RangePolicyKind::preferred_many)) {
        ::fixy::check::pass(test, "  [skipped] the kernel refuses a bind, its read or the word preferred_many\n");
        return;
    }
    auto const require_forms = [test](RangePolicyKind kind) noexcept {
        for (NodePolicyForm const low :
             ::fixy::FixedArray<NodePolicyForm, 2>{NodePolicyForm::plain, NodePolicyForm::static_nodes})
            for (NodePolicyForm const high :
                 ::fixy::FixedArray<NodePolicyForm, 2>{NodePolicyForm::plain, NodePolicyForm::static_nodes})
                CRUCIBLE_TEST_ASSERT(test, keeps_forms_apart(test, low, high, kind));
    };
    require_forms(RangePolicyKind::preferred_many);
    fp::Child child = fp::spawn_child(test, [test, &require_forms] noexcept {
                          if (!refuse_preferred_many(os::Errno::einval)) fp::exit_now(test, kNoFilter);
                          require_forms(RangePolicyKind::preferred);
                      }).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
        return;
    }
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "two forms of the policy of a node keep two neighbour ranges apart\n");
}

// On a host with two nodes, a bind to node 1 before the first touch sends each
// page to node 1.  The kernel gives a page to another node when node 1 gives
// none, and it counts that page in numa_foreign of node 1.  The free
// pages of a node are a fact of the whole host, so the first page is on node 1,
// or numa_foreign of node 1 grew over the write (judge_first_page).  A host
// with one node refuses the bind, and the test skips.
void test_bind_places_the_pages(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end(ByteCount{2 * kMebibyte}, os::ReserveAlignment::page);
    os::Placement const second = os::Placement::on_node(os::NumaNodeId::constant<1>());
    if (reservation.bind(reservation.whole(), second) != second) {
        ::fixy::check::pass(test, "  [skipped] the host has one node\n");
        return;
    }
    os::CommittedRange const committed = commit_whole(reservation);
    ::fixy::Option<::fixy::numa::NodeAllocationCounters> const before = counters_of_node_one(test);
    write_each_page(reservation.bytes_of(committed), 0x01);
    ::fixy::Option<::fixy::numa::NodeAllocationCounters> const after = counters_of_node_one(test);
    os::NumaNodeId const node =
        reservation.node_of_first_page(committed).expect("the census reads the node of a touched page");
    ::fixy::Option<NodeOneGrowth> const growth = before.match(
        [&after](::fixy::numa::NodeAllocationCounters const& first) noexcept {
            return after.match(
                [&first](::fixy::numa::NodeAllocationCounters const& last) noexcept {
                    return ::fixy::Option<NodeOneGrowth>::some(
                        NodeOneGrowth{.hit = last.hit >= first.hit ? last.hit - first.hit : 0,
                                      .foreign = last.foreign >= first.foreign ? last.foreign - first.foreign : 0});
                },
                []() noexcept { return ::fixy::Option<NodeOneGrowth>{}; });
        },
        []() noexcept { return ::fixy::Option<NodeOneGrowth>{}; });
    FirstPageVerdict const verdict =
        judge_first_page({.node = node, .pages = 2 * kMebibyte / host_page_bytes(), .growth = growth});
    if (verdict == FirstPageVerdict::uncounted) {
        ::fixy::check::pass(test, "  [skipped] the first page is off node 1, and the counters of node 1 did not "
                                  "count the write\n");
        return;
    }
    if (verdict == FirstPageVerdict::fell_back) {
        ::fixy::report(::fixy::Sink::Err,
                       "  [fallback] the first page is on node {}, and numa_foreign of node 1 grew\n", node.raw());
    }
    CRUCIBLE_TEST_ASSERT(test, verdict != FirstPageVerdict::misplaced);
    os::NumaNodeSet both{};
    both.set(os::NumaNodeId::constant<0>());
    both.set(os::NumaNodeId::constant<1>());
    os::Reservation interleaved = reserve_or_end(ByteCount{2 * kMebibyte}, os::ReserveAlignment::page);
    CRUCIBLE_TEST_ASSERT(test, interleaved.bind(interleaved.whole(), os::Placement::interleaved(both))
                                   == os::Placement::interleaved(both));
    ::fixy::check::pass(test, "a bind to node 1 puts the first page on node 1\n");
}

void test_current_node(::fixy::TestRunnerCtx const& test) {
    os::NumaNodeId const node = os::current_node().expect("getcpu gives the node of the calling thread");
    CRUCIBLE_TEST_ASSERT(test, node.raw() < os::kMaxNumaNodes);
    ::fixy::check::pass(test, "getcpu gives the node of the calling thread\n");
}

// The node of the first page of a run: an error for a run of no byte and for a page with no
// frame, and the answer of the reservation for a page that holds a byte.  A host that refuses
// the query refuses it at the two doors.
void test_node_of_a_run(::fixy::TestRunnerCtx const& test) {
    ::foundation::core::View<std::uint8_t const> const no_bytes{};
    CRUCIBLE_TEST_ASSERT(test, os::node_of_first_page(no_bytes).err() == ::fixy::some(os::Errno::einval));

    os::Reservation reservation = reserve_or_end(ByteCount{2 * kMebibyte}, os::ReserveAlignment::page);
    os::CommittedRange const committed = commit_whole(reservation);
    CRUCIBLE_TEST_ASSERT(test, os::node_of_first_page(reservation.bytes_of(committed)).is_err());
    write_each_page(reservation.bytes_of(committed), 0x01);
    CRUCIBLE_TEST_ASSERT(test, os::node_of_first_page(reservation.bytes_of(committed)).ok()
                                   == reservation.node_of_first_page(committed).ok());
    ::fixy::check::pass(test, "the node of a run is the node of its first page, and an error with no frame\n");
}

void test_grow_keeps_each_byte(::fixy::TestRunnerCtx const& test) {
    ::fixy::FixedArray<os::ReserveAlignment, 2> const alignments{os::ReserveAlignment::page,
                                                                 os::ReserveAlignment::huge_page};
    for (os::ReserveAlignment const alignment : alignments) {
        os::Reservation reservation = reserve_or_end(ByteCount{4 * kMebibyte}, alignment);
        os::CommittedRange const before = commit_whole(reservation);
        write_each_page(reservation.bytes_of(before), 0x6d);
        CRUCIBLE_TEST_ASSERT(test, reservation.grow(ByteCount{16 * kMebibyte}).is_ok());
        CRUCIBLE_TEST_ASSERT(test, reservation.size() == ByteCount{16 * kMebibyte});
        if (alignment == os::ReserveAlignment::huge_page) {
            CRUCIBLE_TEST_ASSERT(test, reservation.address_of(reservation.whole()) % kHugePageBytes.raw() == 0);
        }
        os::CommittedRange const after = commit_whole(reservation);
        ::fixy::View<std::uint8_t> const bytes = reservation.bytes_of(after);
        CRUCIBLE_TEST_ASSERT(test,
                             holds_each_page(bytes.window(0, 4 * kMebibyte).expect("the old part lies inside"), 0x6d));
        CRUCIBLE_TEST_ASSERT(
            test, reads_zero(bytes.window(4 * kMebibyte, 12 * kMebibyte).expect("the new part lies inside")));
    }
    ::fixy::check::pass(test, "a grow keeps each byte, and the alignment of a huge page\n");
}

void test_grow_refusals(::fixy::TestRunnerCtx const& test) {
    std::size_t const page = host_page_bytes();
    os::Reservation reservation = reserve_or_end(ByteCount{4 * kMebibyte}, os::ReserveAlignment::page);
    CRUCIBLE_TEST_ASSERT(test,
                         reservation.grow(ByteCount{kMebibyte}).err().value_or(os::Errno::eio) == os::Errno::einval);
    CRUCIBLE_TEST_ASSERT(test, reservation.grow(ByteCount{4 * kMebibyte}).is_ok());
    os::CommittedRange const half =
        reservation.commit(reservation.range(start_at(0), ByteCount{2 * kMebibyte}).expect("the first half is a range"))
            .expect("the host commits the first half");
    CRUCIBLE_TEST_ASSERT(test, reservation.grow(ByteCount{8 * kMebibyte}).err().value_or(os::Errno::eio)
                                   == os::Errno::efault);
    CRUCIBLE_TEST_ASSERT(test, reservation.size() == ByteCount{4 * kMebibyte});
    *reservation.bytes_of(half).get(page).expect("a byte of the first half lies in its View") = 0x2e;
    ::fixy::check::pass(test, "a grow refuses a smaller count and a reservation of two kinds of access\n");
}

// Two reservations of 4 MiB, and the second 2 MiB of the one beside the first 2 MiB of the other.
constexpr os::HostCommit kNoLimit = os::HostCommit::has_no_limit;

struct PagesToMove final {
    os::Reservation source = reserve_or_end(ByteCount{4 * kMebibyte}, os::ReserveAlignment::huge_page);
    os::Reservation target = reserve_or_end(ByteCount{4 * kMebibyte}, os::ReserveAlignment::huge_page);
    os::CommittedRange whole_source = commit_whole(source);
    os::CommittedRange whole_target = commit_whole(target);
    os::CommittedRange from =
        source.part_of(whole_source, start_at(2 * kMebibyte), ByteCount{2 * kMebibyte}).expect("a half is a part");
    os::CommittedRange to =
        target.part_of(whole_target, start_at(0), ByteCount{2 * kMebibyte}).expect("a half is a part");

    PagesToMove() noexcept {
        write_each_page(source.bytes_of(whole_source), 0x51);
        write_each_page(target.bytes_of(whole_target), 0x13);
    }
};

// A locked source refuses the move before the kernel does anything, so both ranges keep their bytes.
void test_move_of_locked_pages(::fixy::TestRunnerCtx const& test) {
    PagesToMove moved{};
    os::CommittedRange const first_page =
        moved.source.part_of(moved.from, start_at(2 * kMebibyte), ByteCount{host_page_bytes()})
            .expect("a page is a part");
    pages::lock_pages(grant_startup(), crucible::test::door_key_v<crucible::test::DoorCall::mlock>,
                      pages::storage_of(moved.source.bytes_of(first_page)))
        .expect("a lock of one page fits below the limit");
    CRUCIBLE_TEST_ASSERT(test, moved.target.move_pages_from(moved.source, moved.from, moved.to, kNoLimit).err()
                                   == ::fixy::some(os::Errno::einval));
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(moved.source.bytes_of(moved.whole_source), 0x51));
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(moved.target.bytes_of(moved.whole_target), 0x13));
    ::fixy::check::pass(test, "a move of locked pages is refused, and both ranges keep their bytes\n");
}

// With a limit of the address space, the kernel could end the map of the target and give no new one.  So the door refuses
// the move before it does anything.  The limit here is far above the size of the process, so it refuses no map.
void test_move_under_a_limit(::fixy::TestRunnerCtx const& test) {
    constexpr ByteCount kRoom{std::size_t{1} << 32};
    ::fixy::process::ChildReport const report = ::crucible::test::run_under_limit_as_is(test, kRoom, [test] noexcept {
        PagesToMove pages{};
        CRUCIBLE_TEST_ASSERT(test, pages.target.move_pages_from(pages.source, pages.from, pages.to, kNoLimit).err()
                                       == ::fixy::some(os::Errno::enomem));
        CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.source.bytes_of(pages.whole_source), 0x51));
        CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.target.bytes_of(pages.whole_target), 0x13));
    });
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "a move under a limit of the address space leaves the bytes of both ranges\n");
}

// The process sets a limit of its data below the bytes that it can write.  The kernel would end the map of the target and
// refuse each new one, so the door refuses the move before that.
void test_move_under_a_data_limit(::fixy::TestRunnerCtx const& test) {
    if constexpr (::crucible::test::kHasMapsOfSanitizer) {
        static_cast<void>(test);
        ::foundation::core::report(
            ::foundation::core::Sink::Err,
            "a move under a limit of the data: SKIPPED (the sanitizer maps memory of its own)\n");
        return;
    }
    ::crucible::test::require_clean_exit(
        test,
        fp::wait(fp::spawn_child(
                     test,
                     [&test] noexcept {
                         PagesToMove pages{};
                         CRUCIBLE_TEST_ASSERT(test, ::crucible::test::limit_data_of_process(kMebibyte));
                         CRUCIBLE_TEST_ASSERT(
                             test, pages.target.move_pages_from(pages.source, pages.from, pages.to, kNoLimit).err()
                                       == ::fixy::some(os::Errno::enomem));
                         CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.source.bytes_of(pages.whole_source), 0x51));
                         CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.target.bytes_of(pages.whole_target), 0x13));
                     })
                     .expect("the test starts a child"))
            .expect("the test waits for its child"));
    ::fixy::check::pass(test, "a move under a limit of the data leaves the bytes of both ranges\n");
}

// Two policies cut the range of the source into two mappings.  Up to Linux 6.16, the kernel ends the map of the target
// before it refuses a move of both, so the door asks first.  Each half alone moves.
void test_move_from_two_mappings(::fixy::TestRunnerCtx const& test) {
    PagesToMove pages{};
    auto const half_of = [](os::Reservation& owner, os::CommittedRange const& whole, std::size_t start) noexcept {
        return owner.part_of(whole, start_at(start), ByteCount{kMebibyte}).expect("a half is a part");
    };
    os::CommittedRange const low = half_of(pages.source, pages.from, 2 * kMebibyte);
    os::CommittedRange const high = half_of(pages.source, pages.from, 3 * kMebibyte);
    CRUCIBLE_TEST_ASSERT(test, pages.source.lies_in_one_mapping(pages.from));
    bool const is_bound = pages.source.bind_to_node(
        pages.source.range(start_at(3 * kMebibyte), ByteCount{kMebibyte}).expect("the last part is a range"),
        os::NumaNodeId::constant<0>(), os::NodePolicyForm::static_nodes);
    if (!is_bound) {
        ::fixy::check::pass(test, "  [skipped] the kernel refuses a bind\n");
        return;
    }
    CRUCIBLE_TEST_ASSERT(test, !pages.source.lies_in_one_mapping(pages.from));
    CRUCIBLE_TEST_ASSERT(test, pages.source.lies_in_one_mapping(low) && pages.source.lies_in_one_mapping(high));
    CRUCIBLE_TEST_ASSERT(test, pages.target.move_pages_from(pages.source, pages.from, pages.to, kNoLimit).err()
                                   == ::fixy::some(os::Errno::efault));
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.source.bytes_of(pages.whole_source), 0x51));
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.target.bytes_of(pages.whole_target), 0x13));
    os::HostCommit const host = os::read_host_commit();
    CRUCIBLE_TEST_ASSERT(
        test, pages.target.move_pages_from(pages.source, high, half_of(pages.target, pages.to, 0), host).is_ok());
    CRUCIBLE_TEST_ASSERT(test, reads_zero(pages.source.bytes_of(high)));
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.target.bytes_of(half_of(pages.target, pages.to, 0)), 0x51));
    ::fixy::check::pass(test, "a move from two mappings is refused, and a move of each one runs\n");
}

void test_move_of_pages(::fixy::TestRunnerCtx const& test) {
    PagesToMove pages{};
    CRUCIBLE_TEST_ASSERT(test,
                         pages.target.move_pages_from(pages.source, pages.from, pages.to, os::HostCommit::limited).err()
                             == ::fixy::some(os::Errno::enomem));
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.target.bytes_of(pages.to), 0x13));
    CRUCIBLE_TEST_ASSERT(
        test, pages.target.move_pages_from(pages.source, pages.from, pages.to, os::read_host_commit()).is_ok());
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.target.bytes_of(pages.to), 0x51));
    CRUCIBLE_TEST_ASSERT(test, reads_zero(pages.source.bytes_of(pages.from)));
    // The other halves keep their bytes, and both ranges take writes.
    CRUCIBLE_TEST_ASSERT(test, *pages.source.bytes_of(pages.whole_source).get(0).expect("a byte") == 0x51);
    CRUCIBLE_TEST_ASSERT(test, *pages.target.bytes_of(pages.whole_target).get(2 * kMebibyte).expect("a byte") == 0x13);
    write_each_page(pages.source.bytes_of(pages.from), 0x52);
    write_each_page(pages.target.bytes_of(pages.to), 0x53);
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.source.bytes_of(pages.from), 0x52));
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.target.bytes_of(pages.to), 0x53));
    ::fixy::check::pass(test, "a move of pages takes the bytes, and the range of the source reads zero\n");
}

// The kernel leaves its map, a hole or a foreign map at the target.  The target has a map again after the first two, and
// the third one ends the process, because the foreign map stands inside of the reservation.
void test_refused_move_of_pages(::fixy::TestRunnerCtx const& test) {
    using ::crucible::test::RefusedPlace;
    auto const move_and_write = [test](RefusedPlace left) noexcept {
        PagesToMove pages{};
        if (!::crucible::test::refuse_moves(left)) fp::exit_now(test, kNoFilter);
        CRUCIBLE_TEST_ASSERT(test, pages.target.move_pages_from(pages.source, pages.from, pages.to, kNoLimit).err()
                                       == ::fixy::some(os::Errno::enomem));
        CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.source.bytes_of(pages.whole_source), 0x51));
        // The door wrote a mark there.
        CRUCIBLE_TEST_ASSERT(test, *pages.target.bytes_of(pages.to).get(0).expect("a byte") == 0);
        write_each_page(pages.target.bytes_of(pages.whole_target), 0x54);
        CRUCIBLE_TEST_ASSERT(test, holds_each_page(pages.target.bytes_of(pages.whole_target), 0x54));
    };
    for (RefusedPlace const left : ::fixy::FixedArray<RefusedPlace, 2>{RefusedPlace::kept, RefusedPlace::hole}) {
        fp::Child child = fp::spawn_child(test, [&move_and_write, left] noexcept {
                              move_and_write(left);
                          }).expect("the test starts a child");
        fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
        if (report.is_exit_with(kNoFilter)) {
            ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
            return;
        }
        if (!report.is_exit_with(0)) {
            ::fixy::report(::fixy::Sink::Err, "the child of the place {} wrote:\n{}\n", static_cast<std::uint8_t>(left),
                           report.output());
        }
        CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    }
    ::fixy::check::expect_dies(
        test, [&move_and_write] noexcept { move_and_write(RefusedPlace::foreign); },
        "the place has no map of the reservation any more");
    ::fixy::check::pass(test, "a refused move of pages leaves the source and a mapped target\n");
}

// The body of a child whose kernel refuses the move of a grow.  The reservation keeps its
// bytes, the door gives a place of its own back, and it ends no map of another thread.
void grow_with_a_refused_move(::fixy::TestRunnerCtx const& test, ::crucible::test::RefusedPlace left) {
    os::Reservation reservation = reserve_or_end(ByteCount{4 * kMebibyte}, os::ReserveAlignment::huge_page);
    os::CommittedRange const committed = commit_whole(reservation);
    write_each_page(reservation.bytes_of(committed), 0x37);
    if (!::crucible::test::refuse_moves(left)) fp::exit_now(test, kNoFilter);
    os::Errno const refusal = reservation.grow(ByteCount{8 * kMebibyte}).err().value_or(os::Errno::eio);
    CRUCIBLE_TEST_ASSERT(test, refusal == os::Errno::enomem);
    ::crucible::test::RefusedMove const move = ::crucible::test::last_refused_move();
    CRUCIBLE_TEST_ASSERT(test, move.first != 0 && move.bytes == 8 * kMebibyte);
    if (left == ::crucible::test::RefusedPlace::foreign) {
        CRUCIBLE_TEST_ASSERT(test, ::crucible::test::holds_foreign_word(move));
    } else {
        CRUCIBLE_TEST_ASSERT(test, ::crucible::test::record_of_mapping(test, move.first).is_none());
    }
    CRUCIBLE_TEST_ASSERT(test, reservation.size() == ByteCount{4 * kMebibyte});
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(reservation.bytes_of(committed), 0x37));
}

// The kernel leaves each of the three things at the new place of a refused move.
void test_refused_move_of_a_grow(::fixy::TestRunnerCtx const& test) {
    using ::crucible::test::RefusedPlace;
    ::fixy::FixedArray<RefusedPlace, 3> const places{RefusedPlace::kept, RefusedPlace::hole, RefusedPlace::foreign};
    for (RefusedPlace const left : places) {
        fp::Child child = fp::spawn_child(test, [test, left] noexcept {
                              grow_with_a_refused_move(test, left);
                          }).expect("the test starts a child");
        fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
        if (report.is_exit_with(kNoFilter)) {
            ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
            return;
        }
        if (!report.is_exit_with(0)) {
            ::fixy::report(::fixy::Sink::Err, "the child of the place {} wrote:\n{}\n", static_cast<std::uint8_t>(left),
                           report.output());
        }
        CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    }
    ::fixy::check::pass(test, "a refused move of a grow keeps each byte, and it ends no foreign map\n");
}

// An owner that asks for the unmap of its reservation has no range after it, and a second request
// has nothing to do.
void test_try_unmap_ends_the_range(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end(ByteCount{4 * kMebibyte}, os::ReserveAlignment::huge_page);
    std::uint64_t const first = reservation.address_of(reservation.whole());
    CRUCIBLE_TEST_ASSERT(test, ::crucible::test::record_of_mapping(test, first).is_some());
    CRUCIBLE_TEST_ASSERT(test, reservation.try_unmap().is_ok() && reservation.size() == ByteCount{std::size_t{0}});
    CRUCIBLE_TEST_ASSERT(test, ::crucible::test::record_of_mapping(test, first).is_none());
    CRUCIBLE_TEST_ASSERT(test, reservation.try_unmap().is_ok());
    ::fixy::check::pass(test, "a request for the unmap of a reservation ends its range\n");
}

// The kernel refuses an unmap inside one mapping at vm.max_map_count, and a filter gives that error
// here.  The reservation keeps its range and each byte.  At its end, the range waits for a later one
// (foundation/os/RangeEnd.h), and the process goes on.
void test_refused_unmap_keeps_the_range(::fixy::TestRunnerCtx const& test) {
    constexpr ::fixy::ByteCount kRefused{12 * kMebibyte};
    fp::Child child = fp::spawn_child(test, [test, kRefused] noexcept {
                          os::Reservation reservation = reserve_or_end(kRefused, os::ReserveAlignment::huge_page);
                          os::CommittedRange const committed = commit_whole(reservation);
                          write_each_page(reservation.bytes_of(committed), 0x37);
                          bool const is_filtered =
                              ::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::munmap,
                                                             .argument = ::crucible::test::CallArgument::second,
                                                             .value = kRefused.raw(),
                                                             .error = ::fixy::some(os::Errno::enomem)});
                          if (!is_filtered) fp::exit_now(test, kNoFilter);
                          os::Errno const refusal = reservation.try_unmap().err().value_or(os::Errno::eio);
                          CRUCIBLE_TEST_ASSERT(test, refusal == os::Errno::enomem && reservation.size() == kRefused);
                          CRUCIBLE_TEST_ASSERT(test, holds_each_page(reservation.bytes_of(committed), 0x37));
                      }).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
        return;
    }
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "a refused unmap keeps the range, and it waits after the end of its reservation\n");
}

// The ranges of a test of decommit_all: kTestRanges ranges of two pages, and two pages that no range
// holds after each of them.
constexpr std::size_t kTestRanges = 5;
constexpr std::uint8_t kWritten = 0x4d;

// Writes each page of a fresh reservation, gives the ranges back, and ends the test when a range does
// not read zero or a page that no range holds lost its bytes.  A lock holds the first page of the range
// in the middle, where the kernel has MADV_DONTNEED_LOCKED.
void require_ranges_go_back(::fixy::TestRunnerCtx const& test) {
    std::size_t const page = host_page_bytes();
    os::Reservation reservation = reserve_or_end(ByteCount{kTestRanges * 4 * page}, os::ReserveAlignment::page);
    os::CommittedRange const whole = commit_whole(reservation);
    write_each_page(reservation.bytes_of(whole), kWritten);
    ByteCount const one_page{page};
    ByteCount const two_pages{2 * page};
    auto const pages_at = [&reservation, &whole, page](std::size_t first, ByteCount bytes) noexcept {
        return reservation.part_of(whole, start_at(first * page), bytes).expect("the pages lie in the committed range");
    };
    bool const has_locked_advice =
        os::judge_flag(os::KernelFlag::advise_dont_need_locked, os::running_kernel()) == os::FlagVerdict::admitted;
    if (CRUCIBLE_TEST_UNDER_EMULATOR == 0 && has_locked_advice) {
        pages::lock_pages(grant_startup(), crucible::test::door_key_v<crucible::test::DoorCall::mlock>,
                          pages::storage_of(reservation.bytes_of(pages_at(kTestRanges / 2 * 4, one_page))))
            .expect("a lock of one page fits below the limit");
    }
    os::DecommitRanges ranges{};
    for (std::size_t rank = 0; rank < kTestRanges; ++rank) {
        static_cast<void>(ranges.append(pages_at(rank * 4, two_pages)).expect("the list has room for each range"));
    }
    CRUCIBLE_TEST_ASSERT(test, reservation.decommit_all(ranges).is_empty());
    for (std::size_t rank = 0; rank < kTestRanges; ++rank) {
        CRUCIBLE_TEST_ASSERT(test, reads_zero(reservation.bytes_of(pages_at(rank * 4, two_pages))));
        CRUCIBLE_TEST_ASSERT(test, holds_each_page(reservation.bytes_of(pages_at(rank * 4 + 2, two_pages)), kWritten));
    }
}

// The calls that a filter answers or ends the process at: a madvise of one range of the test, and the
// call for all of them.  The runtime of a sanitizer makes calls of madvise too, with other lengths.
[[nodiscard]] ::crucible::test::FilteredCall one_range_call() noexcept {
    return {.call = ::crucible::test::FilteredSyscall::madvise,
            .argument = ::crucible::test::CallArgument::second,
            .value = ::fixy::narrow<std::uint32_t>(2 * host_page_bytes()).expect("two pages fit the word of a filter")};
}
constexpr ::crucible::test::FilteredCall kManyRangesCall{.call = ::crucible::test::FilteredSyscall::process_madvise,
                                                         .argument = ::crucible::test::CallArgument::third,
                                                         .value = kTestRanges};

// True when the kernel takes many ranges in one call.
[[nodiscard]] bool has_many_ranges_call() noexcept {
    return CRUCIBLE_TEST_UNDER_EMULATOR == 0
        && os::judge_flag(os::KernelFlag::advise_ranges, os::running_kernel()) == os::FlagVerdict::admitted;
}

// Runs body in a child, and gives the report of the child, or none when the host refuses a filter.
// body gives false for such a host.
template <class Body>
[[nodiscard]] ::fixy::Option<fp::ChildReport> report_of_filtered_child(::fixy::TestRunnerCtx const& test, Body body) {
    fp::Child child = fp::spawn_child(test, [test, body] noexcept {
                          if (!body()) fp::exit_now(test, kNoFilter);
                      }).expect("the test starts a child");
    fp::ChildReport report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
        return ::fixy::none;
    }
    return ::fixy::some(std::move(report));
}

// One call gives each range back, also when a lock holds one page of a range in the middle.  In the
// child, a madvise of one range ends the process.
void test_decommit_all_takes_one_call(::fixy::TestRunnerCtx const& test) {
    require_ranges_go_back(test);
    os::Reservation reservation = reserve_or_end(ByteCount{host_page_bytes()}, os::ReserveAlignment::page);
    CRUCIBLE_TEST_ASSERT(test, reservation.decommit_all(os::DecommitRanges{}).is_empty());
    if (!has_many_ranges_call()) return;

    auto const body = [test]() noexcept {
        if (!::crucible::test::end_process_at(one_range_call())) return false;
        require_ranges_go_back(test);
        return true;
    };
    CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, body), );
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "one call gives many ranges back, also a range that a lock holds in part\n");
}

// A process that refuses process_madvise takes one madvise for each range, and it asks for the refused
// call one time.  A second such call would end the child.  The control child shows that the filter ends
// a process that asks.
void test_decommit_all_learns_a_refused_call(::fixy::TestRunnerCtx const& test) {
    ::fixy::FixedArray<os::Errno, 4> const refusals{os::Errno::enosys, os::Errno::eperm, os::Errno::ebadf,
                                                    os::Errno::einval};
    for (os::Errno const refusal : refusals) {
        auto const body = [test, refusal]() noexcept {
            ::crucible::test::FilteredCall refused = kManyRangesCall;
            refused.error = ::fixy::some(refusal);
            CRUCIBLE_TEST_ASSERT(test, os::has_call_for_ranges() == has_many_ranges_call());
            if (!::crucible::test::filter_call(refused)) return false;
            require_ranges_go_back(test);
            CRUCIBLE_TEST_ASSERT(test, !os::has_call_for_ranges());
            if (!::crucible::test::end_process_at(kManyRangesCall)) return false;
            require_ranges_go_back(test);
            return true;
        };
        CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, body), );
        ::crucible::test::require_clean_exit(test, report);
    }
    if (has_many_ranges_call()) {
        auto const control = [test]() noexcept {
            if (!::crucible::test::end_process_at(kManyRangesCall)) return false;
            require_ranges_go_back(test);
            return true;
        };
        CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, control), );
        CRUCIBLE_TEST_ASSERT(test, report.is_signaled_by(::crucible::test::kFilterSignal));
    }
    ::fixy::check::pass(test, "a process that refuses the call for many ranges asks for it one time\n");
}

// A refusal for one call only, such as one for want of memory, leaves the next call possible.
void test_decommit_all_asks_again_after_a_lack_of_memory(::fixy::TestRunnerCtx const& test) {
    if (!has_many_ranges_call()) return;
    auto const body = [test]() noexcept {
        ::crucible::test::FilteredCall refused = kManyRangesCall;
        refused.error = ::fixy::some(os::Errno::enomem);
        if (!::crucible::test::filter_call(refused)) return false;
        require_ranges_go_back(test);
        CRUCIBLE_TEST_ASSERT(test, os::has_call_for_ranges());
        if (!::crucible::test::end_process_at(kManyRangesCall)) return false;
        require_ranges_go_back(test);
        return true;
    };
    CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, body), );
    CRUCIBLE_TEST_ASSERT(test, report.is_signaled_by(::crucible::test::kFilterSignal));
    ::fixy::check::pass(test, "a call for many ranges that found no memory leaves the next one possible\n");
}

// The first of two ranges is the cause of the refusal: the call for both and each madvise of the first
// one give the same error.  The set names the first range, the second one goes back, and the next call
// for both ranges reaches the kernel, where the second filter ends the child.
void test_decommit_all_asks_again_after_a_refused_range(::fixy::TestRunnerCtx const& test) {
    if (!has_many_ranges_call()) return;
    ::fixy::FixedArray<os::Errno, 2> const refusals{os::Errno::einval, os::Errno::eperm};
    for (os::Errno const refusal : refusals) {
        auto const body = [test, refusal]() noexcept {
            std::size_t const page = host_page_bytes();
            ByteCount const three_pages{3 * page};
            os::Reservation reservation = reserve_or_end(ByteCount{8 * page}, os::ReserveAlignment::page);
            os::CommittedRange const whole = commit_whole(reservation);
            os::CommittedRange const first =
                reservation.part_of(whole, start_at(0), three_pages).expect("the first three pages");
            os::CommittedRange const second =
                reservation.part_of(whole, start_at(4 * page), ByteCount{2 * page}).expect("two later pages");
            os::DecommitRanges ranges{};
            static_cast<void>(ranges.append(first).expect("an empty list has room"));
            static_cast<void>(ranges.append(second).expect("the list has room for two ranges"));
            write_each_page(reservation.bytes_of(whole), kWritten);
            ::crucible::test::FilteredCall both = kManyRangesCall;
            both.value = 2;
            ::crucible::test::FilteredCall refused_both = both;
            refused_both.error = ::fixy::some(refusal);
            ::crucible::test::FilteredCall refused_first = one_range_call();
            refused_first.value =
                ::fixy::narrow<std::uint32_t>(three_pages.raw()).expect("three pages fit the word of a filter");
            refused_first.error = ::fixy::some(refusal);
            if (!::crucible::test::filter_call(refused_both)) return false;
            if (!::crucible::test::filter_call(refused_first)) return false;
            os::DecommitRangeSet const refused = reservation.decommit_all(ranges);
            CRUCIBLE_TEST_ASSERT(test, refused.size() == 1 && refused.test(::foundation::core::index<0>()));
            CRUCIBLE_TEST_ASSERT(test, holds_each_page(reservation.bytes_of(first), kWritten));
            CRUCIBLE_TEST_ASSERT(test, reads_zero(reservation.bytes_of(second)));
            if (!::crucible::test::end_process_at(both)) return false;
            static_cast<void>(reservation.decommit_all(ranges));
            return true;
        };
        CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, body), );
        CRUCIBLE_TEST_ASSERT(test, report.is_signaled_by(::crucible::test::kFilterSignal));
    }
    ::fixy::check::pass(test, "one refused range does not end the call for many ranges\n");
}

// Three ranges that pass the bytes of one call: the kernel stops in the middle range.  Its length is
// the length of no other range, so a filter can refuse it alone.
constexpr std::size_t kLargeRange = std::size_t{1} << 30;

// Gives the three ranges back, and gives the set of the refused ones.  Each range that is not in the set
// must read zero in its last page, and each other one must keep that page.
[[nodiscard]] os::DecommitRangeSet give_large_ranges_back(::fixy::TestRunnerCtx const& test) {
    std::size_t const page = host_page_bytes();
    os::Reservation reservation = reserve_or_end(ByteCount{3 * kLargeRange}, os::ReserveAlignment::page);
    os::CommittedRange const whole = commit_whole(reservation);
    os::DecommitRanges ranges{};
    std::size_t start = 0;
    ::fixy::FixedArray<std::size_t, 3> const lengths{kLargeRange, kLargeRange + page, 2 * page};
    for (std::size_t const bytes : lengths) {
        os::CommittedRange const range =
            reservation.part_of(whole, start_at(start), ByteCount{bytes}).expect("a part of the reservation");
        *reservation.bytes_of(range).get(bytes - page).expect("the last page of the range") = kWritten;
        static_cast<void>(ranges.append(range).expect("the list has room for each range"));
        start += bytes;
    }
    os::DecommitRangeSet const refused = reservation.decommit_all(ranges);
    std::size_t rank = 0;
    for (os::CommittedRange const& range : ranges) {
        bool const is_refused = refused.test(::fixy::Index<os::kMaxDecommitRanges>::mask(rank));
        std::uint8_t const last = *reservation.bytes_of(range).get(range.size().raw() - page).expect("the last page");
        CRUCIBLE_TEST_ASSERT(test, last == (is_refused ? kWritten : std::uint8_t{0}));
        ++rank;
    }
    return refused;
}

// One call of the kernel goes through less than 2 GiB, and the ranges past that count go back too.  A
// refusal of the middle range stays with that range.
void test_decommit_all_goes_on_after_a_stop(::fixy::TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, give_large_ranges_back(test).is_empty());
    auto const body = [test]() noexcept {
        std::uint32_t const refused_bytes = ::fixy::narrow<std::uint32_t>(kLargeRange + host_page_bytes())
                                                .expect("the length fits the word of a filter");
        if (!::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::madvise,
                                            .argument = ::crucible::test::CallArgument::second,
                                            .value = refused_bytes,
                                            .error = ::fixy::some(os::Errno::enomem)})) {
            return false;
        }
        os::DecommitRangeSet const refused = give_large_ranges_back(test);
        CRUCIBLE_TEST_ASSERT(test, refused.size() == 1);
        CRUCIBLE_TEST_ASSERT(test, refused.test(::foundation::core::index<1>()));
        return true;
    };
    CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, body), );
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "a stop of the one call and a refused range leave no later range behind\n");
}

// An offer of many ranges makes one call, and the kernel can take each page of them.  A write after the offer ends
// it, so that page keeps its bytes in a shortage, as each page that no range holds.  A process that refuses the
// call for many ranges takes one madvise for each range.
void require_ranges_are_offered(::fixy::TestRunnerCtx const& test) {
    std::size_t const page = host_page_bytes();
    os::Reservation reservation = reserve_or_end(ByteCount{kTestRanges * 4 * page}, os::ReserveAlignment::page);
    os::CommittedRange const whole = commit_whole(reservation);
    write_each_page(reservation.bytes_of(whole), kWritten);
    os::DecommitRanges ranges{};
    for (std::size_t rank = 0; rank < kTestRanges; ++rank) {
        static_cast<void>(ranges
                              .append(reservation.part_of(whole, start_at(rank * 4 * page), ByteCount{2 * page})
                                          .expect("the pages lie in the committed range"))
                              .expect("the list has room for each range"));
    }
    // The thread can be on another CPU than at its writes, and the offer passes over a page in the batch of that CPU.
    ::crucible::test::settle_new_pages();
    CRUCIBLE_TEST_ASSERT(test, reservation.offer_all(ranges).is_empty());
    constexpr std::uint8_t kLater = 0x2e;
    ::fixy::View<std::uint8_t> const bytes = reservation.bytes_of(whole);
    *bytes.get(page).expect("the second page of the first range") = kLater;
    // The kernel can hold a page for a moment and pass over it, so the test asks for it again.
    std::uintptr_t const first = reservation.address_of(reservation.whole());
    auto const count_zeros = [&bytes, page]() noexcept {
        std::size_t zeros = 0;
        for (std::size_t index = 0; index < kTestRanges * 4; ++index)
            zeros += *bytes.get(index * page).expect("a page of the reservation") == 0 ? 1U : 0U;
        return zeros;
    };
    constexpr std::size_t kOffered = 2 * kTestRanges - 1;
    for (std::uint32_t tries = 0; tries < 20 && count_zeros() != kOffered; ++tries)
        ::crucible::test::take_offered_pages(first, bytes.size());
    CRUCIBLE_TEST_ASSERT(test, count_zeros() == kOffered);
    for (std::size_t index = 0; index < kTestRanges * 4; ++index) {
        std::uint8_t const seen = *bytes.get(index * page).expect("a page of the reservation");
        std::uint8_t const kept = index == 1 ? kLater : kWritten;
        CRUCIBLE_TEST_ASSERT(test, seen == (index % 4 < 2 && index != 1 ? std::uint8_t{0} : kept));
    }
}

void test_offer_all_takes_one_call(::fixy::TestRunnerCtx const& test) {
    if (CRUCIBLE_TEST_UNDER_EMULATOR != 0) return;
    require_ranges_are_offered(test);
    os::Reservation reservation = reserve_or_end(ByteCount{host_page_bytes()}, os::ReserveAlignment::page);
    CRUCIBLE_TEST_ASSERT(test, reservation.offer_all(os::DecommitRanges{}).is_empty());
    if (has_many_ranges_call()) {
        auto const body = [test]() noexcept {
            if (!::crucible::test::end_process_at(one_range_call())) return false;
            require_ranges_are_offered(test);
            return true;
        };
        CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, body), );
        ::crucible::test::require_clean_exit(test, report);
    }
    auto const alone = [test]() noexcept {
        ::crucible::test::FilteredCall refused = kManyRangesCall;
        refused.error = ::fixy::some(os::Errno::enosys);
        if (!::crucible::test::filter_call(refused)) return false;
        require_ranges_are_offered(test);
        return true;
    };
    CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, alone), );
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "one call offers many ranges, and a write ends the offer of its page\n");
}

// A kernel with no such advice refuses it with einval.  Then the set names each range, each page keeps its bytes in a
// shortage, and no other advice gives a frame back in its place.
void test_refused_offer_keeps_the_bytes(::fixy::TestRunnerCtx const& test) {
    if (CRUCIBLE_TEST_UNDER_EMULATOR != 0) return;
    auto const body = [test]() noexcept {
        ::crucible::test::FilteredCall refused = kManyRangesCall;
        refused.value = 2;
        refused.error = ::fixy::some(os::Errno::einval);
        if (!::crucible::test::filter_call(refused)) return false;
        if (!::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::madvise,
                                            .argument = ::crucible::test::CallArgument::third,
                                            .value = os::kAdviseFree,
                                            .error = ::fixy::some(os::Errno::einval)})) {
            return false;
        }
        os::Reservation reservation = reserve_or_end(ByteCount{host_page_bytes()}, os::ReserveAlignment::page);
        os::CommittedRange const committed = commit_whole(reservation);
        write_each_page(reservation.bytes_of(committed), kWritten);
        os::DecommitRanges ranges{};
        static_cast<void>(ranges.append(committed).expect("an empty list has room"));
        static_cast<void>(ranges.append(committed).expect("the list has room for two ranges"));
        CRUCIBLE_TEST_ASSERT(test, reservation.offer_all(ranges).size() == 2);
        CRUCIBLE_TEST_ASSERT(test, reservation.offer(committed).err().is_some_and([](auto const& refusal) noexcept {
            return refusal.error == os::Errno::einval;
        }));
        ::crucible::test::take_offered_pages(reservation.address_of(reservation.whole()), committed.size().raw());
        CRUCIBLE_TEST_ASSERT(test, holds_each_page(reservation.bytes_of(committed), kWritten));
        return true;
    };
    CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, body), );
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "a refused offer keeps each page and its bytes\n");
}

// A reservation of some pages, with each page written.
[[nodiscard]] os::Reservation written_reservation() noexcept {
    os::Reservation written = reserve_or_end(ByteCount{8 * host_page_bytes()}, os::ReserveAlignment::page);
    write_each_page(written.bytes_of(commit_whole(written)), kWritten);
    return written;
}

// One range of each of three reservations goes back in one call, and the pages beside the ranges keep
// their bytes.  In the child, a madvise of one range ends the process.
void test_decommit_each_takes_one_call(::fixy::TestRunnerCtx const& test) {
    if (!has_many_ranges_call()) return;
    auto const body = [test]() noexcept {
        constexpr std::size_t kOwners = 3;
        std::size_t const page = host_page_bytes();
        os::Reservation first = written_reservation();
        os::Reservation second = written_reservation();
        os::Reservation third = written_reservation();
        auto owners = [&first, &second, &third](std::size_t place, os::DecommitUse const& use) noexcept {
            use(place == 0 ? first : place == 1 ? second : third);
        };
        os::DecommitRanges ranges{};
        for (std::size_t place = 0; place < kOwners; ++place) {
            auto add = [&ranges, place, page](os::Reservation& owner) noexcept {
                static_cast<void>(
                    ranges
                        .append(owner.part_of(commit_whole(owner), start_at((place + 1) * page), ByteCount{2 * page})
                                    .expect("two pages"))
                        .expect("the list has room for each range"));
            };
            owners(place, os::DecommitUse{add});
        }
        if (!::crucible::test::end_process_at(one_range_call())) return false;
        CRUCIBLE_TEST_ASSERT(test, os::decommit_each(ranges, os::DecommitOwners{owners}).is_empty());
        for (std::size_t place = 0; place < kOwners; ++place) {
            os::CommittedRange const given = *ranges.get(place).expect("the list holds each range");
            auto look = [&test, &given, place, page](os::Reservation& owner) noexcept {
                CRUCIBLE_TEST_ASSERT(test, reads_zero(owner.bytes_of(given)));
                os::CommittedRange const whole = commit_whole(owner);
                os::CommittedRange const before =
                    owner.part_of(whole, start_at(place * page), ByteCount{page}).expect("the page before the range");
                os::CommittedRange const after =
                    owner.part_of(whole, start_at((place + 3) * page), ByteCount{page}).expect("the page after it");
                CRUCIBLE_TEST_ASSERT(test, holds_each_page(owner.bytes_of(before), kWritten));
                CRUCIBLE_TEST_ASSERT(test, holds_each_page(owner.bytes_of(after), kWritten));
            };
            owners(place, os::DecommitUse{look});
        }
        return true;
    };
    CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, body), );
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "one call gives a range of each of some reservations back\n");
}

// A range at the place of another reservation ends the process before the call.
void test_decommit_each_refuses_a_foreign_range(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            os::Reservation first = written_reservation();
            os::Reservation second = written_reservation();
            os::DecommitRanges ranges{};
            static_cast<void>(ranges.append(commit_whole(second)).expect("an empty list has room"));
            auto owners = [&first](std::size_t /*place*/, os::DecommitUse const& use) noexcept { use(first); };
            static_cast<void>(os::decommit_each(ranges, os::DecommitOwners{owners}));
        },
        "a range of a different reservation reached the reservation");
}

// Under a limit of the address space, the kernel admits a commit while its bytes and one period of
// the places of spans fit.  The door gives its map back, so a hundred questions get one answer.
void test_admits_commit(::fixy::TestRunnerCtx const& test) {
    constexpr ::fixy::ByteCount kRoom{2 * os::kSpanPlacePeriod.raw()};
    ::fixy::process::ChildReport const report = ::crucible::test::run_under_limit_as_is(test, kRoom, [test] noexcept {
        for (std::size_t round = 0; round < 100; ++round) {
            CRUCIBLE_TEST_ASSERT(test, os::admits_commit(ByteCount{os::kSpanPlacePeriod.raw() / 2}));
            CRUCIBLE_TEST_ASSERT(test, os::admits_commit(ByteCount{std::size_t{1}}));
            CRUCIBLE_TEST_ASSERT(test, !os::admits_commit(kRoom));
            CRUCIBLE_TEST_ASSERT(test, !os::admits_commit(ByteCount{~std::size_t{0}}));
        }
    });
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "the kernel admits a commit that fits, and the question keeps no map\n");
}

// The memory of the host is the sum of the two totals of /proc/meminfo.
void test_page_tells_its_frame(::fixy::TestRunnerCtx const& test) {
    os::Reservation memory =
        os::reserve_read_write(ByteCount{2 * kMebibyte}, os::ReserveAlignment::huge_page).expect("the host maps 2 MiB");
    static_cast<void>(memory.advise_no_huge(memory.whole()));
    os::CommittedRange const whole =
        memory.commit(memory.whole()).expect("a read-write reservation has no call to refuse");
    auto const page_at = [&memory, &whole](std::size_t number) noexcept {
        return memory.part_of(whole, start_at(number * host_page_bytes()), ByteCount{host_page_bytes()})
            .expect("a page is a part");
    };
    CRUCIBLE_TEST_ASSERT(test, !memory.holds_frame(page_at(0)) && !memory.holds_frame(page_at(1)));
    write_each_page(memory.bytes_of(page_at(1)), 0x31);
    CRUCIBLE_TEST_ASSERT(test, !memory.holds_frame(page_at(0)) && memory.holds_frame(page_at(1)));
    CRUCIBLE_TEST_ASSERT(test, !memory.holds_frame(page_at(2)));
    // The answer for a longer range is the one of its first page.
    auto const from_page = [&memory, &whole](std::size_t number) noexcept {
        return memory.part_of(whole, start_at(number * host_page_bytes()), ByteCount{2 * host_page_bytes()})
            .expect("two pages are a part");
    };
    CRUCIBLE_TEST_ASSERT(test, !memory.holds_frame(from_page(0)) && memory.holds_frame(from_page(1)));
    CRUCIBLE_TEST_ASSERT(test, memory.decommit(page_at(1), os::PurgeKind::dont_need).is_ok());
    CRUCIBLE_TEST_ASSERT(test, !memory.holds_frame(page_at(1)));
    // A kernel that refuses the question tells of no page, and then each page counts as one with a frame.
    fp::ChildReport const report =
        fp::wait(
            fp::spawn_child(test,
                            [&test, &memory, &page_at] noexcept {
                                if (!::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::mincore,
                                                                    .mask = 0,
                                                                    .error = ::fixy::some(os::Errno::eperm)}))
                                    fp::exit_now(test, kNoFilter);
                                CRUCIBLE_TEST_ASSERT(test, memory.holds_frame(page_at(1)));
                            })
                .expect("the test starts a child"))
            .expect("the test waits for its child");
    if (!report.is_exit_with(kNoFilter)) ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "a page tells its frame after a write, and no frame before it and after a decommit\n");
}

// A limit of the process counts as one of the host, and so does a refused question.
void test_process_commit(::fixy::TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, os::read_process_commit() == os::read_host_commit());
    auto const body = [&test] noexcept {
        if (!::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::getrlimit,
                                            .argument = ::crucible::test::CallArgument::first,
                                            .value = os::kLimitOfData,
                                            .error = ::fixy::some(os::Errno::eperm)}))
            fp::exit_now(test, kNoFilter);
        CRUCIBLE_TEST_ASSERT(test, os::read_process_commit() == os::HostCommit::limited);
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        ::fixy::report(::fixy::Sink::Err, "test_process_commit: SKIPPED (the host refuses a filter)\n");
        return;
    }
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    ::fixy::check::pass(test, "a limit of the process is a limit of its commits\n");
}

void test_read_host_memory(::fixy::TestRunnerCtx const& test) {
    ::foundation::core::FixedText<16384> text{};
    CRUCIBLE_TEST_ASSERT(test, os::read_file(test.cap().io, test.cap().block, "/proc/meminfo", text).is_ok());
    std::uint64_t total = 0;
    ::fixy::TextView rest = text.view();
    while (rest.size() != 0) {
        std::size_t const line_size = ::foundation::core::find(rest, '\n').value_or(rest.size());
        ::fixy::TextView const line = rest.prefix_up_to(line_size);
        rest = rest.suffix_after(line_size + 1);
        total += ::crucible::test::bytes_of_line(line, ::fixy::TextView{"MemTotal:"}).value_or(0);
        total += ::crucible::test::bytes_of_line(line, ::fixy::TextView{"SwapTotal:"}).value_or(0);
    }
    CRUCIBLE_TEST_ASSERT(test, total != 0 && os::read_host_memory() == ::fixy::some(ByteCount{total}));
    ::fixy::check::pass(test, "the memory of the host is its memory and its swap\n");
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[child-reads-reserved]: the child reads a reserved page that no commit opened, which faults")
namespace {

// Reads the byte at an address of a reserved page.
[[nodiscard]] std::uint8_t read_reserved_byte(std::uintptr_t address) noexcept {
    return *__builtin_bit_cast(std::uint8_t const volatile*, address);
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// The child faults: it ends by SIGSEGV, or by the report of a sanitizer that
// catches the fault, which names it.
void test_reserved_page_faults(::fixy::TestRunnerCtx const& test) {
    fp::Child child = fp::spawn_child(test, [] noexcept {
                          os::Reservation reservation =
                              reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
                          std::uint8_t const byte = read_reserved_byte(reservation.address_of(reservation.whole()));
                          ::fixy::report(::fixy::Sink::Err, "the read gave {} and did not fault\n", byte);
                      }).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    bool const is_fault_signal = report.is_signaled_by(kFaultSignal);
    bool const is_sanitizer_fault = ::fixy::find(report.output(), ::fixy::TextView{"SEGV"}).is_some();
    if (!is_fault_signal && !is_sanitizer_fault) {
        ::fixy::report(::fixy::Sink::Err, "the child ended with the kind {} and the number {}, and wrote:\n{}\n",
                       static_cast<std::uint8_t>(report.end().kind), report.end().number, report.output());
    }
    CRUCIBLE_TEST_ASSERT(test, is_fault_signal || is_sanitizer_fault);
    ::fixy::check::pass(test, "a read of a reserved page that no commit opened faults\n");
}

// A read-write reservation reads zero before a commit, at the alignment that
// it asks for, and its commit gives the zero bytes.  It refuses an empty
// count, as a reserve does.
void test_read_write_reserve(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = os::reserve_read_write(ByteCount{6 * kMebibyte}, os::ReserveAlignment::huge_page)
                                      .expect("the host maps a read-write reservation");
    std::uintptr_t const first = reservation.address_of(reservation.whole());
    CRUCIBLE_TEST_ASSERT(test, first % kHugePageBytes.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, read_reserved_byte(first) == 0 && read_reserved_byte(first + 6 * kMebibyte - 1) == 0);
    os::CommittedRange const committed = commit_whole(reservation);
    ::fixy::View<std::uint8_t> const bytes = reservation.bytes_of(committed);
    CRUCIBLE_TEST_ASSERT(test, bytes.size() == 6 * kMebibyte && *bytes.get(0).expect("the range holds a byte") == 0);
    CRUCIBLE_TEST_ASSERT(test,
                         os::reserve_read_write(ByteCount{0}, os::ReserveAlignment::page).err().value_or(os::Errno::eio)
                             == os::Errno::einval);
    ::fixy::check::pass(test, "a read-write reservation reads zero before its commit, at its alignment\n");
}

// The exit code of a child on a host that refuses a lock of the later maps, and on one with no lock at the touch.
constexpr int kNoLock = 77;

// A process that locks its later maps takes no frame for a closed part that opens.  A write takes the frame of its page,
// and the lock holds this page.  The child has the lock limit of the host, 8 MiB as a rule, so the door can take no more.
void test_closed_part_of_a_process_that_locks(::fixy::TestRunnerCtx const& test) {
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
    constexpr bool kLocksLaterMaps = false;
#else
    constexpr bool kLocksLaterMaps = CRUCIBLE_TEST_UNDER_EMULATOR == 0;
#endif
    if constexpr (!kLocksLaterMaps) {
        static_cast<void>(test);
        ::fixy::report(::fixy::Sink::Err,
                       "[skipped] a sanitizer drops the lock of the later maps, and qemu-user locks its own memory\n");
        return;
    }
    constexpr ByteCount kBytes{4 * kMebibyte};
    fp::Child child =
        fp::spawn_child(test, [test, kBytes] noexcept {
            if (!lock_later_maps()) fp::exit_now(test, kNoLock);
            os::Reservation reservation = os::reserve_closed(kBytes, os::ReserveAlignment::huge_page)
                                              .expect("the lock limit of the host holds the reservation");
            CRUCIBLE_TEST_ASSERT(test, reservation.open_part(reservation.whole()).is_ok());
            std::uintptr_t const first = reservation.address_of(reservation.whole());
            auto const resident = [&test, first]() noexcept {
                return ::crucible::test::record_of_mapping(test, first).expect("a mapping holds it").resident_bytes;
            };
            CRUCIBLE_TEST_ASSERT(test, resident() == 0);
            os::CommittedRange const committed = commit_whole(reservation);
            *reservation.bytes_of(committed).get(0).expect("the range holds a byte") = 1;
            CRUCIBLE_TEST_ASSERT(test, resident() == host_page_bytes());
            // Only a decommit of a locked range takes the second advice.
            CRUCIBLE_TEST_ASSERT(
                test, !gives_kind(reservation.decommit(committed, os::PurgeKind::dont_need), os::PurgeKind::dont_need));
        }).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (report.is_exit_with(kNoLock)) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a lock of the later maps of a child\n");
        return;
    }
    crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "a closed part of a process that locks its maps opens with no frame\n");
}

// The door of a closed reservation issues no change of an access, and a read of a part that nobody opened faults.  So the
// map is closed from its first moment, and the kernel cannot join it with a written map beside it.  The open part serves.
void test_closed_part_faults(::fixy::TestRunnerCtx const& test) {
    fp::Child child =
        fp::spawn_child(test, [test] noexcept {
            os::Reservation reservation = os::reserve_closed(ByteCount{4 * kMebibyte}, os::ReserveAlignment::huge_page)
                                              .expect("the host maps a closed reservation");
            std::uintptr_t const first = reservation.address_of(reservation.whole());
            os::ReservedRange const low = reservation.range(start_at(0), ByteCount{kMebibyte}).expect("a part of it");
            CRUCIBLE_TEST_ASSERT(test, reservation.open_part(low).is_ok());
            CRUCIBLE_TEST_ASSERT(test, read_reserved_byte(first + kMebibyte - 1) == 0);
            ::fixy::report(::fixy::Sink::Err, "the open part reads\n");
            std::uint8_t const byte = read_reserved_byte(first + kMebibyte);
            ::fixy::report(::fixy::Sink::Err, "the read gave {} and did not fault\n", byte);
        }).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(test, ::fixy::find(report.output(), ::fixy::TextView{"the open part reads"}).is_some());
    CRUCIBLE_TEST_ASSERT(test, report.is_signaled_by(kFaultSignal)
                                   || ::fixy::find(report.output(), ::fixy::TextView{"SEGV"}).is_some());
    fp::Child silent = fp::spawn_child(test, [test] noexcept {
                           // A mask of zero names each call.
                           if (!::crucible::test::end_process_at(::crucible::test::FilteredCall{
                                   .call = ::crucible::test::FilteredSyscall::mprotect, .mask = 0}))
                               fp::exit_now(test, kNoLock);
                           os::Reservation const reservation =
                               os::reserve_closed(ByteCount{64 * kMebibyte}, os::ReserveAlignment::huge_page)
                                   .expect("the host maps a closed reservation");
                           CRUCIBLE_TEST_ASSERT(test, reservation.size().raw() == 64 * kMebibyte);
                       }).expect("the test starts a child");
    fp::ChildReport const quiet = fp::wait(std::move(silent)).expect("the test waits for its child");
    if (!quiet.is_exit_with(kNoLock)) crucible::test::require_clean_exit(test, quiet);
    ::fixy::check::pass(test, "a read of a closed part of a reservation faults\n");
}

void test_range_of_another_reservation_dies(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            os::Reservation first = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
            os::Reservation second = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
            static_cast<void>(second.commit(first.whole()));
        },
        ::fixy::TextView{"PageSource: a range of a different reservation reached"});
    // A range of an ended reservation reached a new reservation of the same
    // size at the same address before: its first byte and its size passed
    // each check of the door.
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            ::fixy::Option<os::CommittedRange> kept{};
            {
                os::Reservation ended = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
                kept = ::fixy::Option<os::CommittedRange>::some(commit_whole(ended));
            }
            os::Reservation next = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
            os::CommittedRange const old = std::move(kept).expect("the range of the ended reservation");
            static_cast<void>(next.bytes_of(old));
        },
        ::fixy::TextView{"PageSource: a range of a different reservation reached"});
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            os::Reservation reservation = reserve_or_end(ByteCount{4 * kMebibyte}, os::ReserveAlignment::huge_page);
            os::CommittedRange const old = commit_whole(reservation);
            // A reservation of a huge page always moves at a grow.
            reservation.grow(ByteCount{8 * kMebibyte}).expect("the host grows the reservation");
            static_cast<void>(reservation.bytes_of(old));
        },
        ::fixy::TextView{"PageSource: a range of the reservation at"});
    ::fixy::check::pass(test, "a range of a different or an ended reservation, or of the old place of a grow, ends "
                              "the process\n");
}

// Two parameters of each of the next two functions name one reservation, so the
// rule use-after-move does not see that the old name moved.

void check_the_old_name(::fixy::TestRunnerCtx const& test, os::Reservation& reservation, os::Reservation& old_name) {
    os::Reservation moved{std::move(reservation)};
    CRUCIBLE_TEST_ASSERT(test, moved.size() == ByteCount{kMebibyte});
    CRUCIBLE_TEST_ASSERT(test, old_name.size() == ByteCount{std::size_t{0}});
    CRUCIBLE_TEST_ASSERT(test, old_name.range(start_at(0), moved.page_size()).is_none());
}

void read_under_the_old_name(os::Reservation& reservation, os::Reservation& old_name,
                             os::CommittedRange const& range) noexcept {
    os::Reservation moved{std::move(reservation)};
    static_cast<void>(old_name.bytes_of(range));
}

void test_old_name_of_a_reservation_holds_no_range(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
    check_the_old_name(test, reservation, reservation);
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            os::Reservation live = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
            os::CommittedRange const range = commit_whole(live);
            read_under_the_old_name(live, live, range);
        },
        ::fixy::TextView{"PageSource: a range of the reservation at"});
    ::fixy::check::pass(test, "the old name of a moved reservation has no range, and an old range ends the process\n");
}

// A count of /proc/self/statm, by its place in the line.
enum class PageCount : std::uint8_t {
    // The pages of the address space that the process mapped.
    mapped = 0,
    // The pages with a frame.
    resident = 1,
};

// The pages of the process of the count.
[[nodiscard]] std::uint64_t count_pages(::fixy::TestRunnerCtx const& test, PageCount count) noexcept {
    ::foundation::core::FixedText<256> text{};
    CRUCIBLE_TEST_ASSERT(test, os::read_file(test.cap().io, test.cap().block, "/proc/self/statm", text).is_ok());
    std::uint64_t pages = 0;
    std::uint32_t field = 0;
    for (char const character : text.view()) {
        if (character == ' ') {
            ++field;
            continue;
        }
        if (field == static_cast<std::uint32_t>(count) && character >= '0' && character <= '9') {
            pages = pages * 10 + static_cast<std::uint64_t>(character - '0');
        }
    }
    return pages;
}

// A process with its most mappings refuses the unmap of an edge.  The filter gives enomem to each unmap
// from 16 MiB up to 32 MiB.  The two edges of a map at a place of a span have a period of 32 MiB less one
// page together, so the larger one meets the filter.  Each range of the cases below is larger than a
// period.  An unmap of a signal stack or of a sanitizer is smaller, so the kernel still takes it.
constexpr std::uint32_t kLargerEdge = std::uint32_t{16} << 20;
constexpr ::crucible::test::FilteredCall kRefusedEdges{.call = ::crucible::test::FilteredSyscall::munmap,
                                                       .argument = ::crucible::test::CallArgument::second,
                                                       .mask = 0xFF000000,
                                                       .value = kLargerEdge,
                                                       .error = ::fixy::some(os::Errno::enomem)};
constexpr ByteCount kEdgedRange{64 * kMebibyte};
constexpr ByteCount kGrown{128 * kMebibyte};

// The edges stay mapped, and no range of the reservation reaches them.  A grow needs a place with no
// edge, so it is refused and keeps each byte.  The end of the reservation unmaps the edges too, also
// after a move of the object.
void test_refused_edges_stay_with_the_range(::fixy::TestRunnerCtx const& test) {
    auto const body = [test]() noexcept {
        std::uint64_t const page = host_page_bytes();
        os::Reservation trimmed = reserve_or_end(kEdgedRange, os::ReserveAlignment::span_place);
        os::CommittedRange const trimmed_range = commit_whole(trimmed);
        write_each_page(trimmed.bytes_of(trimmed_range), 0x35);
        if (!::crucible::test::filter_call(kRefusedEdges)) return false;
        std::uint64_t const before = count_pages(test, PageCount::mapped);
        {
            os::Reservation edged = reserve_or_end(kEdgedRange, os::ReserveAlignment::span_place);
            std::uint64_t const taken = (count_pages(test, PageCount::mapped) - before) * page;
            CRUCIBLE_TEST_ASSERT(test, taken >= kEdgedRange.raw() + kLargerEdge);
            CRUCIBLE_TEST_ASSERT(test, edged.size() == kEdgedRange);
            CRUCIBLE_TEST_ASSERT(test, edged.address_of(edged.whole()) % ::foundation::core::kHugePageBytes.raw() == 0);
            CRUCIBLE_TEST_ASSERT(test, edged.range(start_at(kEdgedRange.raw()), ByteCount{page}).is_none());
            os::CommittedRange const committed = commit_whole(edged);
            write_each_page(edged.bytes_of(committed), 0x36);
            // The first grow meets the edges of the reservation, and the second one those of its new place.
            CRUCIBLE_TEST_ASSERT(test, edged.grow(kGrown).err() == ::fixy::some(os::Errno::enomem));
            CRUCIBLE_TEST_ASSERT(test, trimmed.grow(kGrown).err() == ::fixy::some(os::Errno::enomem));
            CRUCIBLE_TEST_ASSERT(test, holds_each_page(edged.bytes_of(committed), 0x36));
            CRUCIBLE_TEST_ASSERT(test, holds_each_page(trimmed.bytes_of(trimmed_range), 0x35));
            os::Reservation const target{std::move(edged)};
            CRUCIBLE_TEST_ASSERT(test, target.size() == kEdgedRange);
        }
        std::uint64_t const after = count_pages(test, PageCount::mapped);
        CRUCIBLE_TEST_ASSERT(test, after < before + ::foundation::core::kHugePageBytes.raw() / page);
        return true;
    };
    CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, body), );
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "an edge that the kernel keeps goes back with the range\n");
}

// A thread at the limit makes a reservation, and its larger edge stays.  The thread of the case has no
// filter.  So its grow gives the edge back before the move, and the end leaves no part of the first map
// behind.  A reservation that gave its range back has no edge, and its grow is refused.
void test_grow_gives_the_kept_edges_back(::fixy::TestRunnerCtx const& test) {
    auto const body = [test]() noexcept {
        ::fixy::Option<os::Reservation> held{};
        ::fixy::Option<os::Reservation> ended{};
        bool is_filtered = false;
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::thread::run_joined_raw_probe(
            bg, test, "a thread with a filter of its unmaps makes the reservations of the case",
            ::fixy::thread::ThreadOptions{},
            [&held, &ended, &is_filtered] noexcept {
                is_filtered = ::crucible::test::filter_call(kRefusedEdges);
                if (!is_filtered) return;
                held.fill(reserve_or_end(kEdgedRange, os::ReserveAlignment::span_place));
                ended.fill(reserve_or_end(kEdgedRange, os::ReserveAlignment::span_place));
            })
            .expect("the host starts the thread of the case");
        if (!is_filtered) return false;
        os::Reservation emptied = std::move(ended).expect("the thread made two reservations");
        CRUCIBLE_TEST_ASSERT(test, emptied.try_unmap().is_ok() && emptied.grow(kGrown).is_err());
        std::uint64_t const page = host_page_bytes();
        std::uint64_t const before = count_pages(test, PageCount::mapped);
        {
            os::Reservation grown = std::move(held).expect("the thread made two reservations");
            write_each_page(grown.bytes_of(commit_whole(grown)), 0x37);
            CRUCIBLE_TEST_ASSERT(test, grown.grow(kGrown).is_ok());
            ::fixy::View<std::uint8_t> const bytes = grown.bytes_of(commit_whole(grown));
            ::fixy::View<std::uint8_t> const old = bytes.window(0, kEdgedRange.raw()).expect("the first half");
            CRUCIBLE_TEST_ASSERT(test, holds_each_page(old, 0x37));
        }
        std::uint64_t const given = (before - count_pages(test, PageCount::mapped)) * page;
        CRUCIBLE_TEST_ASSERT(test, given >= kEdgedRange.raw() + kLargerEdge);
        return true;
    };
    CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, body), );
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "a grow gives the kept edges back before its move\n");
}

// Two thousand reservations at the limit, each with its edges, leave no address space behind.  The
// owner of each second one asks for the unmap, and the others end.  One page that each second round
// leaves is two times the bytes that the test lets pass.
void test_rounds_at_the_limit_keep_the_address_space(::fixy::TestRunnerCtx const& test) {
    constexpr std::uint32_t kRounds = 2000;
    auto const body = [test]() noexcept {
        if (!::crucible::test::filter_call(kRefusedEdges)) return false;
        std::uint64_t const before = count_pages(test, PageCount::mapped);
        for (std::uint32_t round = 0; round < kRounds; ++round) {
            os::Reservation edged = reserve_or_end(kEdgedRange, os::ReserveAlignment::span_place);
            if (round % 2 == 0) CRUCIBLE_TEST_ASSERT(test, edged.try_unmap().is_ok());
        }
        std::uint64_t const after = count_pages(test, PageCount::mapped);
        CRUCIBLE_TEST_ASSERT(test, after < before + ::foundation::core::kHugePageBytes.raw() / host_page_bytes());
        return true;
    };
    CRUCIBLE_LET_ELSE(report, report_of_filtered_child(test, body), );
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "two thousand reservations at the limit of the mappings leave no map\n");
}

// The end of a reservation of 2 GiB with no commit writes no shadow of a
// sanitizer: the resident pages grow by at most 16 MiB.  An unpoison of the
// whole range before a raw unmap wrote 256 MiB of shadow.
void test_end_of_a_large_reservation_writes_no_shadow(::fixy::TestRunnerCtx const& test) {
    constexpr std::size_t kLargeBytes = std::size_t{2} << 30;
    constexpr std::uint64_t kLimitBytes = std::uint64_t{16} << 20;
    std::uint64_t const page = host_page_bytes();
    std::uint64_t const before = count_pages(test, PageCount::resident);
    {
        os::Reservation const large = reserve_or_end(ByteCount{kLargeBytes}, os::ReserveAlignment::huge_page);
        static_cast<void>(large.size());
    }
    std::uint64_t const after = count_pages(test, PageCount::resident);
    std::uint64_t const grown = after > before ? (after - before) * page : 0;
    if (grown > kLimitBytes) {
        ::fixy::report(::fixy::Sink::Err, "the end of a reservation of 2 GiB grew the resident bytes by {}\n", grown);
    }
    CRUCIBLE_TEST_ASSERT(test, grown <= kLimitBytes);
    ::fixy::check::pass(test, "the end of a reservation of 2 GiB writes no shadow\n");
}

// Writes that a test of a census skips, because the kernel has no
// PAGEMAP_SCAN and makes no proof of it.
void skip_census() noexcept {
    ::fixy::report(::fixy::Sink::Err,
                   "[skipped] the census: no PAGEMAP_SCAN, as in a kernel before 6.7 or qemu-user\n");
}

// Writes that a test of a booking skips, because the kernel makes no proof of
// the floor of a booking.
void skip_booking() noexcept {
    ::fixy::report(::fixy::Sink::Err, "[skipped] the booking: the kernel is older than 6.10, or it is qemu-user\n");
}

// The release that judges the proof of a census: the release of the kernel.
// qemu user mode gives the program the release of the host, but it has no
// PAGEMAP_SCAN, and it refuses the ioctl with enotty.  Then the release is one
// that lacks the row.
[[nodiscard]] os::KernelVersion release_of_census(::fixy::TestRunnerCtx const& test) {
    os::KernelVersion const running = os::running_kernel();
    if constexpr (CRUCIBLE_TEST_UNDER_EMULATOR == 0) return running;
    CRUCIBLE_LET_ELSE(scan, os::mint_flag_admitted<os::KernelFlag::pagemap_scan>(running), running);
    os::RootSet const set = ::fixy::fs::mint_test_root_set(test, ::fixy::fs::RootPlan{});
    os::Reservation reservation = reserve_or_end(kHugePageBytes, os::ReserveAlignment::huge_page);
    os::CommittedRange const committed = commit_whole(reservation);
    bool const is_refused = reservation.census(test.cap().io, test.cap().block, set.ref(), committed, scan)
                                .is_err_and([](os::Errno error) noexcept { return error == os::Errno::enotty; });
    return is_refused ? os::KernelVersion{.major = 6, .minor = 6, .patch = 0} : running;
}

// A booking of units at a placement, with the tags of the test and the
// proofs of the floor.  The test ends when the host refuses the booking.
[[nodiscard]] os::BookedSpan book_or_end(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots,
                                         os::BookingFloor const& floor, os::SpanUnits units,
                                         os::Placement placement) noexcept {
    return ::fixy::concurrent::book_test_span(test, roots, floor, units, placement)
        .expect("the host books a span of some units");
}

// The census of a range of units with no huge page gives zero huge units, and
// the census of a range that is not whole units, or of too many units, gives
// einval.
void test_census_reads_each_unit(::fixy::TestRunnerCtx const& test) {
    CRUCIBLE_LET_ELSE(scan, os::mint_flag_admitted<os::KernelFlag::pagemap_scan>(release_of_census(test)),
                      skip_census());
    os::RootSet const set = ::fixy::fs::mint_test_root_set(test, ::fixy::fs::RootPlan{});
    os::RootSetRef const roots = set.ref();
    os::Reservation reservation = reserve_or_end(ByteCount{4 * kHugePageBytes.raw()}, os::ReserveAlignment::huge_page);
    static_cast<void>(reservation.advise_no_huge(reservation.whole()));
    os::CommittedRange const committed = commit_whole(reservation);
    CRUCIBLE_TEST_ASSERT(test, reservation.populate(committed).is_ok());
    os::SpanCensus const census = reservation.census(test.cap().io, test.cap().block, roots, committed, scan)
                                      .expect("the census reads a span of four units");
    CRUCIBLE_TEST_ASSERT(test, census.units().raw() == 4 && census.huge_units() == 0);
    CRUCIBLE_TEST_ASSERT(test, census.kind_of(::fixy::index<3>()).is_some_and([](os::PageKind kind) noexcept {
        return kind == os::PageKind::base;
    }) && census.kind_of(::fixy::index<4>()).is_none());

    // The census names the range that it measured, and no other range.
    CRUCIBLE_TEST_ASSERT(test, census.is_census_of(committed));
    os::CommittedRange const first_unit =
        reservation.part_of(committed, start_at(0), kHugePageBytes).expect("the first unit of the span");
    os::CommittedRange const last_unit =
        reservation.part_of(committed, start_at(3 * kHugePageBytes.raw()), kHugePageBytes)
            .expect("the last unit of the span");
    CRUCIBLE_TEST_ASSERT(test, !census.is_census_of(first_unit) && !census.is_census_of(last_unit));
    os::SpanCensus const last_census =
        reservation.census(test.cap().io, test.cap().block, roots, last_unit, scan).expect("the census reads one unit");
    CRUCIBLE_TEST_ASSERT(test, last_census.is_census_of(last_unit) && !last_census.is_census_of(first_unit));
    os::Reservation other = reserve_or_end(ByteCount{4 * kHugePageBytes.raw()}, os::ReserveAlignment::huge_page);
    CRUCIBLE_TEST_ASSERT(test, !census.is_census_of(commit_whole(other)));

    CRUCIBLE_TEST_ASSERT(test,
                         os::SpanUnits::check(0).is_none() && os::SpanUnits::check(os::kMaxSpanUnits + 1).is_none());
    os::Reservation small = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
    os::CommittedRange const part = commit_whole(small);
    CRUCIBLE_TEST_ASSERT(
        test, small.census(test.cap().io, test.cap().block, roots, part, scan).is_err_and([](os::Errno error) noexcept {
            return error == os::Errno::einval;
        }));
    ::fixy::check::pass(test,
                        "a census reads the units of a span, names its range, and refuses a range of no whole units\n");
}

// A census that a test states names the huge units of the test, and it is the
// census of its range and of no other range.  The door refuses a range of no
// whole units, a range that starts inside a unit, and a huge unit past the
// range.  The census reads no kernel, so the test runs on each host.
void test_stated_census_reports_the_units_of_a_test(::fixy::TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end(ByteCount{4 * kHugePageBytes.raw()}, os::ReserveAlignment::huge_page);
    os::CommittedRange const committed = commit_whole(reservation);
    os::SpanUnitSet huge{};
    huge.set(::fixy::index<0>());
    huge.set(::fixy::index<2>());
    os::SpanCensus const census =
        pages::mint_test_census(test, committed, huge).expect("a test states the census of four units");
    CRUCIBLE_TEST_ASSERT(test, census.units().raw() == 4 && census.huge_units() == 2 && !census.is_all_huge());
    CRUCIBLE_TEST_ASSERT(test, census.kind_of(::fixy::index<2>()).is_some_and([](os::PageKind kind) noexcept {
        return kind == os::PageKind::huge;
    }) && census.kind_of(::fixy::index<1>()).is_some_and([](os::PageKind kind) noexcept {
        return kind == os::PageKind::base;
    }));
    CRUCIBLE_TEST_ASSERT(test, census.is_census_of(committed));
    os::CommittedRange const first_unit =
        reservation.part_of(committed, start_at(0), kHugePageBytes).expect("the first unit of the span");
    CRUCIBLE_TEST_ASSERT(test, !census.is_census_of(first_unit));

    os::SpanUnitSet each{};
    each.set(::fixy::index<0>());
    each.set(::fixy::index<1>());
    each.set(::fixy::index<2>());
    each.set(::fixy::index<3>());
    CRUCIBLE_TEST_ASSERT(test,
                         pages::mint_test_census(test, committed, each).is_some_and([](os::SpanCensus const& all) {
                             return all.is_all_huge();
                         }));

    os::SpanUnitSet past{};
    past.set(::fixy::index<4>());
    CRUCIBLE_TEST_ASSERT(test, pages::mint_test_census(test, committed, past).is_none());
    os::CommittedRange const inside =
        reservation.part_of(committed, start_at(kMebibyte), kHugePageBytes).expect("a unit inside the span");
    CRUCIBLE_TEST_ASSERT(test, pages::mint_test_census(test, inside, os::SpanUnitSet{}).is_none());
    os::Reservation small = reserve_or_end(ByteCount{kMebibyte}, os::ReserveAlignment::page);
    CRUCIBLE_TEST_ASSERT(test, pages::mint_test_census(test, commit_whole(small), os::SpanUnitSet{}).is_none());
    ::fixy::check::pass(test, "a test states the huge units of a census of its range, and the door refuses a range "
                              "of no whole units and a unit past the range\n");
}

// A region of MADV_WIPEONFORK keeps its bytes in the parent, and a child of
// fork() reads each byte of it as zero.  The child ends through fatal with a
// text that names what it read, and the parent reads that text
// (expect_dies).  A map of zero bytes is refused.
void test_wipe_on_fork_region_reads_zero_in_a_child(::fixy::TestRunnerCtx const& test) {
    os::WipeOnForkRegion region = os::map_wipe_on_fork_region(test.cap().alloc, ByteCount{3 * host_page_bytes() + 1})
                                      .expect("the host maps a region of four pages");
    CRUCIBLE_TEST_ASSERT(test, region.size().raw() == 4 * host_page_bytes());
    CRUCIBLE_TEST_ASSERT(test, reads_zero(region.bytes()));
    write_each_page(region.bytes(), 0x5A);
    ::fixy::check::expect_dies(
        test,
        [&region] noexcept {
            ::foundation::core::fatal("the child reads zero in each byte of the region: {}",
                                      reads_zero(region.bytes()) ? 1 : 0);
        },
        ::fixy::TextView{"the child reads zero in each byte of the region: 1"});
    CRUCIBLE_TEST_ASSERT(test, holds_each_page(region.bytes(), 0x5A));
    CRUCIBLE_TEST_ASSERT(
        test, os::map_wipe_on_fork_region(test.cap().alloc, ByteCount{0}).is_err_and([](os::Errno error) noexcept {
            return error == os::Errno::einval;
        }));
    ::fixy::check::pass(test, "a region of MADV_WIPEONFORK keeps its bytes in the parent and reads zero in a child\n");
}

// The count of the units of a census whose kind is huge.  Complexity: one
// read for each unit.
[[nodiscard]] std::size_t count_huge_kinds(os::SpanCensus const& census) noexcept {
    std::size_t count = 0;
    for (std::size_t unit = 0; unit < census.units().raw(); ++unit) {
        os::SpanUnitIndex const index = os::SpanUnitIndex::check(unit).expect("a unit of a census");
        bool const is_huge =
            census.kind_of(index).is_some_and([](os::PageKind kind) noexcept { return kind == os::PageKind::huge; });
        count += is_huge ? 1 : 0;
    }
    return count;
}

// A booking gives a whole span that reads zero, and each page of the span
// has a frame: the Rss of its record in /proc/self/smaps.  Its census names
// each unit, and agrees with the AnonHugePages of the record.  The arm of base
// pages gives no huge unit.  A host that gives no huge page gives a span of
// base pages, and the test states it.  The kernel can join the span with a
// neighbor mapping of the same flags into one record, and the test then reads
// no exact count of the record.
void test_booking_gives_a_whole_span(::fixy::TestRunnerCtx const& test) {
    using ::crucible::test::MappingRecord;
    constexpr std::size_t kSpanBytes = 4 * kHugePageBytes.raw();
    CRUCIBLE_LET_ELSE(floor, os::booking_floor_of(release_of_census(test)), skip_booking());
    os::RootSet const set = ::fixy::fs::mint_test_root_set(test, ::fixy::fs::RootPlan{});
    os::BookedSpan span = book_or_end(test, set.ref(), floor, os::SpanUnits::constant<4>(), os::Placement::unknown());
    CRUCIBLE_TEST_ASSERT(test, span.range().size().raw() == kSpanBytes);
    CRUCIBLE_TEST_ASSERT(test, span.placement() == os::Placement::unknown());
    CRUCIBLE_TEST_ASSERT(test, reads_zero(span.bytes()));

    std::uint64_t const first = span.address();
    MappingRecord const record =
        ::crucible::test::record_of_mapping(test, first).expect("/proc/self/smaps holds the record of the span");
    bool const is_own_record = record.range.first == first && record.range.end == first + kSpanBytes;
    CRUCIBLE_TEST_ASSERT(test, record.resident_bytes >= kSpanBytes);
    CRUCIBLE_TEST_ASSERT(test, !is_own_record || record.resident_bytes == kSpanBytes);
    os::SpanCensus const census = span.census().expect("a booking with the proof of PAGEMAP_SCAN gives a census");
    CRUCIBLE_TEST_ASSERT(test, census.is_census_of(span.range()));
    CRUCIBLE_TEST_ASSERT(test, census.units().raw() == 4 && count_huge_kinds(census) == census.huge_units());
    bool const is_base_arm = os::booking_arm_of(span.page_size(), floor.fault()) == os::BookingArm::base_pages;
    CRUCIBLE_TEST_ASSERT(test, !is_base_arm || census.huge_units() == 0);
    if (is_own_record) {
        CRUCIBLE_TEST_ASSERT(test, record.anonymous_huge_bytes == census.huge_units() * kHugePageBytes.raw());
    } else {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the census against AnonHugePages: the span shares its record\n");
    }
    if (census.huge_units() == 0) {
        ::fixy::report(::fixy::Sink::Err, "the host gave no huge page to the booking: THP is off or memory is full\n");
    }
    ::fixy::check::pass(test, "a booking gives a populated span that reads zero, with the census of each unit\n");
}

// A booking keeps the placement that its bind gave: node 0, or the unknown
// placement on a kernel with no NUMA.  A node that the host does not have
// gives the unknown placement.
void test_booking_keeps_its_placement(::fixy::TestRunnerCtx const& test) {
    CRUCIBLE_LET_ELSE(floor, os::booking_floor_of(release_of_census(test)), skip_booking());
    os::Placement const node_zero = os::Placement::on_node(os::NumaNodeId::constant<0>());
    os::RootSet const set = ::fixy::fs::mint_test_root_set(test, ::fixy::fs::RootPlan{});
    os::RootSetRef const roots = set.ref();
    os::BookedSpan const placed = book_or_end(test, roots, floor, os::SpanUnits::constant<1>(), node_zero);
    CRUCIBLE_TEST_ASSERT(test, placed.placement() == node_zero || placed.placement() == os::Placement::unknown());
    os::BookedSpan const refused = book_or_end(test, roots, floor, os::SpanUnits::constant<1>(),
                                               os::Placement::on_node(os::NumaNodeId::constant<62>()));
    CRUCIBLE_TEST_ASSERT(test, refused.placement() == os::Placement::unknown());
    ::fixy::check::pass(test, "a booking keeps the placement that its bind gave\n");
}

// A booking writes the huge pages of its span with the policy of huge pages, and the base pages
// after them with the policy of base pages.  The span keeps the second one.  In a child whose
// filter refuses the second one, the span keeps the first one, so the read shows both.
void test_booking_gives_each_kind_of_page_its_policy(::fixy::TestRunnerCtx const& test) {
    using ::fixy::numa::RangePolicyKind;
    CRUCIBLE_LET_ELSE(floor, os::booking_floor_of(release_of_census(test)), skip_booking());
    os::Placement const node_zero = os::Placement::on_node(os::NumaNodeId::constant<0>());
    os::RootSet const set = ::fixy::fs::mint_test_root_set(test, ::fixy::fs::RootPlan{});
    os::BookedSpan span = book_or_end(test, set.ref(), floor, os::SpanUnits::constant<1>(), node_zero);
    if (span.placement() != node_zero || policy_kind_of(test, span.bytes()).is_none()
        || os::booking_arm_of(span.page_size(), floor.fault()) == os::BookingArm::base_pages) {
        ::fixy::check::pass(test, "  [skipped] the host refuses a bind or its read, or it books no huge page\n");
        return;
    }
    CRUCIBLE_TEST_ASSERT(test, policy_kind_of(test, span.bytes()) == ::fixy::some(kind_for_base_pages()));
    if (kind_for_base_pages() != RangePolicyKind::preferred_many) return;
    fp::Child child =
        fp::spawn_child(test, [test, floor] noexcept {
            if (!refuse_preferred_many(os::Errno::eperm)) fp::exit_now(test, kNoFilter);
            os::RootSet const own = ::fixy::fs::mint_test_root_set(test, ::fixy::fs::RootPlan{});
            os::BookedSpan huge = book_or_end(test, own.ref(), floor, os::SpanUnits::constant<1>(),
                                              os::Placement::on_node(os::NumaNodeId::constant<0>()));
            CRUCIBLE_TEST_ASSERT(test, huge.placement() == os::Placement::unknown());
            CRUCIBLE_TEST_ASSERT(test, policy_kind_of(test, huge.bytes()) == ::fixy::some(RangePolicyKind::preferred));
        }).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
        return;
    }
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "a booking gives its huge pages and its base pages a policy of their own\n");
}

// The floor of a booking holds from Linux 6.10, and a booking asks for huge
// pages only with base pages of 4 KiB, where one unit of 2 MiB is one huge
// page.  The proofs are minted for a release, so the arms run on each host.
void test_booking_arm_of_each_floor(::fixy::TestRunnerCtx const& test) {
    using os::BookingArm;
    using os::KernelVersion;
    os::BookingFloor const floor =
        os::booking_floor_of(KernelVersion{6, 10, 0}).expect("Linux 6.10 holds the floor of a booking");
    CRUCIBLE_TEST_ASSERT(test, os::booking_floor_of(KernelVersion{6, 9, 12}).is_none());
    CRUCIBLE_TEST_ASSERT(test, os::booking_floor_of(KernelVersion{6, 6, 30}).is_none());
    CRUCIBLE_TEST_ASSERT(test,
                         os::booking_arm_of(ByteCount{std::size_t{4} << 10}, floor.fault()) == BookingArm::huge_units);
    CRUCIBLE_TEST_ASSERT(test,
                         os::booking_arm_of(ByteCount{std::size_t{16} << 10}, floor.fault()) == BookingArm::base_pages);
    CRUCIBLE_TEST_ASSERT(test,
                         os::booking_arm_of(ByteCount{std::size_t{64} << 10}, floor.fault()) == BookingArm::base_pages);
    ::fixy::check::pass(test, "a booking holds its floor from Linux 6.10 and asks for huge pages with 4 KiB only\n");
}

// The reader of the advice sees each advice of a reservation, and a booking
// leaves its span advised MADV_NOHUGEPAGE, so no later fault of the span
// compacts.  qemu user mode answers the two advices with success and gives none
// to the kernel, so the reader sees no advice there, and the test prints one skip
// line.
void test_booking_advises_no_huge_page(::fixy::TestRunnerCtx const& test) {
    using ::crucible::test::advice_of_mapping;
    using ::crucible::test::MappingAdvice;
    os::Reservation plain = reserve_or_end(kHugePageBytes, os::ReserveAlignment::huge_page);
    os::ReservedRange const whole = plain.whole();
    static_cast<void>(commit_whole(plain));
    std::uint64_t const plain_first = plain.address_of(whole);
    CRUCIBLE_TEST_ASSERT(test, advice_of_mapping(test, plain_first) == MappingAdvice::none);
    CRUCIBLE_TEST_ASSERT(test, plain.advise_huge(whole, os::Placement::unknown()) == os::HugePageAdvice::advised);
    if (CRUCIBLE_TEST_UNDER_EMULATOR != 0 && advice_of_mapping(test, plain_first) == MappingAdvice::none) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] qemu-user gives no advice of huge pages to the kernel\n");
        return;
    }
    CRUCIBLE_TEST_ASSERT(test, advice_of_mapping(test, plain_first) == MappingAdvice::huge);
    CRUCIBLE_TEST_ASSERT(test, plain.advise_no_huge(whole) == os::HugePageAdvice::advised);
    CRUCIBLE_TEST_ASSERT(test, advice_of_mapping(test, plain_first) == MappingAdvice::no_huge);

    CRUCIBLE_LET_ELSE(floor, os::booking_floor_of(release_of_census(test)), skip_booking());
    os::RootSet const set = ::fixy::fs::mint_test_root_set(test, ::fixy::fs::RootPlan{});
    os::BookedSpan const span =
        book_or_end(test, set.ref(), floor, os::SpanUnits::constant<2>(), os::Placement::unknown());
    std::uint64_t const span_first = span.address();
    CRUCIBLE_TEST_ASSERT(test, advice_of_mapping(test, span_first) == MappingAdvice::no_huge);
    ::fixy::check::pass(test, "a booking leaves its span advised MADV_NOHUGEPAGE\n");
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_reserve_rounds_to_whole_pages(test);
    test_reserve_at_a_huge_page(test);
    test_spans_in_a_row_have_different_places(test);
    test_places_stay_on_units_after_any_count(test);
    test_no_mapping_holds_the_gap_of_two_spans(test);
    test_reserve_refusals(test);
    test_ranges_lie_inside(test);
    test_commit_and_decommit(test);
    test_decommit_of_a_locked_range(test);
    test_step_after_a_refused_decommit(test);
    test_meaning_of_a_populate_einval(test);
    test_populate_changes_no_byte(test);
    test_populate_by_kernel_changes_no_byte(test);
    test_refused_populate_gives_its_errno(test);
    test_refused_populate_touches_no_page(test);
    test_part_of_a_committed_range(test);
    test_huge_pages_change_no_byte(test);
    test_refused_collapse_gives_base_pages(test);
    test_bind_falls_back(test);
    test_first_page_verdict(test);
    test_bind_of_one_node_keeps_to_it(test);
    test_advice_gives_the_policy_of_huge_pages(test);
    test_huge_units_get_their_first_page(test);
    test_forms_of_a_policy(test);
    test_bind_places_the_pages(test);
    test_current_node(test);
    test_node_of_a_run(test);
    test_grow_keeps_each_byte(test);
    test_grow_refusals(test);
    test_refused_move_of_a_grow(test);
    test_move_of_pages(test);
    // qemu-user ignores a limit of the address space.
    if constexpr (CRUCIBLE_TEST_UNDER_EMULATOR == 0) test_move_under_a_limit(test);
    if constexpr (CRUCIBLE_TEST_UNDER_EMULATOR == 0) test_move_under_a_data_limit(test);
    test_move_from_two_mappings(test);
    test_move_of_locked_pages(test);
    test_refused_move_of_pages(test);
    test_try_unmap_ends_the_range(test);
    test_refused_unmap_keeps_the_range(test);
    test_refused_edges_stay_with_the_range(test);
    test_grow_gives_the_kept_edges_back(test);
    test_rounds_at_the_limit_keep_the_address_space(test);
    test_decommit_all_takes_one_call(test);
    test_decommit_all_learns_a_refused_call(test);
    test_decommit_all_asks_again_after_a_lack_of_memory(test);
    test_decommit_all_asks_again_after_a_refused_range(test);
    test_decommit_all_goes_on_after_a_stop(test);
    test_offer_all_takes_one_call(test);
    test_refused_offer_keeps_the_bytes(test);
    test_decommit_each_takes_one_call(test);
    test_decommit_each_refuses_a_foreign_range(test);
    test_admits_commit(test);
    test_page_tells_its_frame(test);
    test_process_commit(test);
    test_read_host_memory(test);
    test_reserved_page_faults(test);
    test_read_write_reserve(test);
    test_closed_part_of_a_process_that_locks(test);
    test_closed_part_faults(test);
    test_range_of_another_reservation_dies(test);
    test_old_name_of_a_reservation_holds_no_range(test);
    test_end_of_a_large_reservation_writes_no_shadow(test);
    test_census_reads_each_unit(test);
    test_stated_census_reports_the_units_of_a_test(test);
    test_wipe_on_fork_region_reads_zero_in_a_child(test);
    test_booking_gives_a_whole_span(test);
    test_booking_keeps_its_placement(test);
    test_booking_gives_each_kind_of_page_its_policy(test);
    test_booking_arm_of_each_floor(test);
    test_booking_advises_no_huge_page(test);
    return 0;
}
