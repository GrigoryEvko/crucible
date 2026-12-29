// The end of a range whose unmap the kernel refuses (foundation/os/RangeEnd.h).
//
// The kernel refuses an unmap inside one mapping with enomem while the process has its most mappings.  In most
// cases here, a filter of the system calls gives this error on one thread, for each unmap of some counts of bytes.
// Each other thread unmaps as before, so an end of the main thread tries the ranges that wait.  Each case runs in a
// child, which starts with an empty table.
//
//   - The end of a reservation goes on, and its range waits.  A late read of the range faults on a kernel with
//     guard marks, and it gives zero on an older one.  The next end of a different owner unmaps the range.
//   - An end tries at most kTriesOfOneEnd ranges, and the next end goes on behind them.  A refused range does not
//     stop the tries.
//   - A queue of owners, whose oldest one ends first, loses no range, because the ranges side by side join.
//   - A range of a file finds a place beside the full places of memory.  In a table alone, such a range takes also
//     the places of memory, and a range of memory takes no place of a file.
//   - A full table loses a range and counts it, and the process goes on.  So does a range that no word can name.
//   - The door marks at most kMarkedBytes until the table is empty again, and the frames of each range go back.
//   - A guarded region and a fenced region whose access the kernel refuses give their error, and their range waits.
//   - An error other than enomem ends the process, at the end of the owner and at a later try.
//   - Two threads end ranges side by side, one with refusals.  Some later ends empty the table.
//   - A child of a fork empties its own table, and the ranges of its parent wait on.
//
// With no sanitizer, one more case fills the mappings of a process up to vm.max_map_count.  Seven owners of one
// kind stand side by side, for each kind that maps memory, and the middle one ends.  The kernel joins the maps of
// the seven, so the range of the middle one waits.

#include <foundation/os/RangeEnd.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/OwnedMmap.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>
#include <foundation/SlotRows.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/alloc/PageOwners.h>
#include <foundation/alloc/ReservedRing.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/GuardedRegion.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/WipeOnForkBox.h>
#include <foundation/permissions/Permission.h>

#include "../filtered_call.h"
#include "limited_child.h"
#include "smaps_record.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
namespace mm = ::fixy::mmap;
namespace os = ::foundation::os;
namespace perm = ::foundation::permissions;

using ::crucible::test::require_clean_exit;
using ::crucible::test::require_death;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

constexpr std::uint32_t kMemoryPlaces = os::kWaitingRanges - os::kFilePlaces;

// The exit codes of a child: a host that refuses a filter, and a late read that gave zero.
constexpr std::uint8_t kNoFilter = 4;
constexpr std::uint8_t kReadZero = 5;

[[nodiscard]] TestRunnerCtx context_of_test() noexcept { return TestRunnerCtx{eff::testing::test()}; }

// The bytes of a huge page and of some more pages.  A reservation of them that starts at a huge page touches no other
// one, because its last huge page is not full.  No edge of a map is as long, so a filter meets only whole ranges.
template <std::size_t Pages>
[[nodiscard]] core::ByteCount bytes_apart() noexcept {
    core::ByteCount const pages =
        core::bytes_of(core::ElementCount{Pages}, os::host_page_bytes()).expect("some pages fit an address");
    return core::checked_add(core::kHugePageBytes, pages).expect("some pages fit an address");
}
// The two sizes of the ranges whose unmap a thread with refusals does not get.
[[nodiscard]] core::ByteCount refused_bytes() noexcept { return bytes_apart<37>(); }
[[nodiscard]] core::ByteCount other_refused_bytes() noexcept { return bytes_apart<41>(); }

// Gives the error to each unmap of the bytes by the calling thread from now on.  The filter compares the low 32 bits
// of the count.
void answer_unmaps(core::ByteCount bytes, os::Errno error) noexcept {
    bool const is_filtered =
        ::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::munmap,
                                       .argument = ::crucible::test::CallArgument::second,
                                       .value = ::fixy::wrapping_narrow<std::uint32_t>(bytes.raw()),
                                       .error = ::fixy::some(error)});
    if (!is_filtered) fp::exit_now(context_of_test(), kNoFilter);
}
void refuse_unmaps_of(core::ByteCount bytes) noexcept { answer_unmaps(bytes, os::Errno::enomem); }

// The first byte of the last range that a thread with refusals ended.
constinit core::Atomic<std::uint64_t> last_first_byte{0};

// A reservation of the bytes, whose first and last byte the owner wrote.
[[nodiscard]] os::Reservation map_a_range(core::ByteCount bytes, os::ReserveAlignment alignment) noexcept {
    os::Reservation reservation = os::reserve_read_write(bytes, alignment).expect("the host maps some pages");
    os::CommittedRange const whole = reservation.commit(reservation.whole()).expect("the pages have access");
    core::View<std::uint8_t> const view = reservation.bytes_of(whole);
    *view.get(0).expect("the range has a byte") = std::uint8_t{0x37};
    *view.get(view.size() - 1).expect("the range has a byte") = std::uint8_t{0x37};
    last_first_byte.store_release(reservation.address_of(reservation.whole()));
    return reservation;
}

// Ends a reservation that touches no other one.
void end_a_reservation(core::ByteCount bytes) noexcept {
    static_cast<void>(map_a_range(bytes, os::ReserveAlignment::huge_page));
}

// An end whose unmap works, so it tries the ranges that wait.
void end_an_owner() noexcept { static_cast<void>(map_a_range(os::host_page_bytes(), os::ReserveAlignment::page)); }

struct PageTag {
    using permission_row = eff::Row<>;
};
using MapCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;

// An owned map of memory of the bytes.
template <class Brand>
[[nodiscard]] auto map_owned(perm::Permission<PageTag, Brand> const& owner, core::ByteCount bytes) noexcept {
    MapCtx const ctx{eff::testing::test()};
    return ::fixy::OwnedMmap<PageTag, mm::prot::WriteCopy, mm::share::Anonymous, Brand>::mint_region(ctx, owner, bytes)
        .expect("the host maps some pages");
}

void end_an_owned_map() noexcept {
    auto owner = perm::mint_permission_root<PageTag>();
    { [[maybe_unused]] auto const region = map_owned(owner, refused_bytes()); }
    ::foundation::linear::drop(std::move(owner));
}

// The bodies that ended with refusals, and the word that ends their threads.
constinit core::Atomic<std::uint32_t> bodies_ended{0};
constinit core::Atomic<bool> can_threads_end{false};

// A thread that ran a body with refusals.  The join of a thread ends the memory of its signal stack on the joiner, which
// has no filter, and that end tries the ranges that wait.  So the thread stays until this object ends, after the checks
// of its case.
class RefusedThread final {
public:
    explicit RefusedThread(::fixy::thread::OwnedThread thread) noexcept : thread_{std::move(thread)} {}
    RefusedThread(RefusedThread const&) = delete("a thread has one owner");
    RefusedThread& operator=(RefusedThread const&) = delete("a thread has one owner");
    ~RefusedThread() { can_threads_end.store_release(true); }

private:
    ::fixy::thread::OwnedThread thread_;
};

// Runs Body on a thread of its own, after a filter that refuses the unmaps of that thread, and gives the thread, which
// makes no call after the body.
template <auto Body>
[[nodiscard]] RefusedThread run_with_refusals() noexcept {
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    std::uint32_t const before = bodies_ended.load_acquire();
    ::fixy::thread::OwnedThread thread =
        ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
            refuse_unmaps_of(refused_bytes());
            refuse_unmaps_of(other_refused_bytes());
            Body();
            static_cast<void>(bodies_ended.fetch_add_acq_rel(1));
            while (!can_threads_end.load_acquire())
                CRUCIBLE_SPIN_PAUSE;
        }).expect("the host starts the thread of the test");
    while (bodies_ended.load_acquire() == before)
        CRUCIBLE_SPIN_PAUSE;
    return RefusedThread{std::move(thread)};
}

template <std::uint32_t Count>
void end_reservations() noexcept {
    for (std::uint32_t index = 0; index < Count; ++index)
        end_a_reservation(refused_bytes());
}

// Runs body in a child, and gives false on a host that refuses the filter.
template <class Body>
[[nodiscard]] bool runs_in_a_child(TestRunnerCtx const& test, Body const& body) {
    fp::Child child = fp::spawn_child(test, body).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a thread\n");
        return false;
    }
    require_clean_exit(test, report);
    return true;
}

[[nodiscard]] bool has_counts(std::uint32_t waiting, std::uint32_t lost) noexcept {
    os::RangeEndCounts const counts = os::range_end_counts();
    return counts.waiting == waiting && counts.lost == lost && counts.kept_frames == 0;
}

[[nodiscard]] bool is_mapped(TestRunnerCtx const& test, std::uint64_t address) noexcept {
    return ::crucible::test::record_of_mapping(test, address).is_some();
}
[[nodiscard]] bool has_frames(TestRunnerCtx const& test, std::uint64_t address) noexcept {
    return ::crucible::test::record_of_mapping(test, address).expect("the range waits").resident_bytes != 0;
}

// True when the kernel has the guard marks.
[[nodiscard]] bool has_marks() noexcept {
    return os::judge_flag(os::KernelFlag::advise_guard_install, os::running_kernel()) == os::FlagVerdict::admitted;
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[late-read]: a read through the address of an ended owner, as a stale pointer makes it")
namespace {
[[nodiscard]] std::uint8_t read_late(std::uint64_t address) noexcept {
    return *__builtin_bit_cast(std::uint8_t const volatile*, address);
}
}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// True when a late read of the address gives zero, and false when it faults.  A fault ends a child with a signal, or
// with the exit code of a sanitizer.
[[nodiscard]] bool reads_zero_late(TestRunnerCtx const& test, std::uint64_t address) {
    fp::Child reader = fp::spawn_child(test, [&test, address] noexcept {
                           if (read_late(address) == 0) fp::exit_now(test, kReadZero);
                       }).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(reader)).expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(test, !report.is_exit_with(0));
    return report.is_exit_with(kReadZero);
}

void a_refused_end_keeps_the_range(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        RefusedThread const refused = run_with_refusals<&end_reservations<1>>();
        std::uint64_t const first = last_first_byte.load_acquire();
        CRUCIBLE_TEST_ASSERT(test, has_counts(1, 0) && is_mapped(test, first));
        CRUCIBLE_TEST_ASSERT(test, reads_zero_late(test, first) == !has_marks());
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(0, 0) && !is_mapped(test, first));
    });
    if (has_run) pass(test, "  a_refused_end_keeps_the_range: PASSED\n");
}

void an_end_tries_some_ranges(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        RefusedThread const refused = run_with_refusals<&end_reservations<2 * os::kTriesOfOneEnd + 1>>();
        CRUCIBLE_TEST_ASSERT(test, has_counts(2 * os::kTriesOfOneEnd + 1, 0));
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(os::kTriesOfOneEnd + 1, 0));
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(1, 0));
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(0, 0));
    });
    if (has_run) pass(test, "  an_end_tries_some_ranges: PASSED\n");
}

// Ends ranges that stay refused, and then as many that a later end can unmap.  Each range is mapped before the first
// one ends, so the thread makes no unmap that works.
void end_refused_ranges_first() noexcept {
    ::fixy::FixedList<os::Reservation, std::size_t{2} * os::kTriesOfOneEnd> held{};
    for (std::uint32_t index = 0; index < 2 * os::kTriesOfOneEnd; ++index) {
        core::ByteCount const bytes = index < os::kTriesOfOneEnd ? other_refused_bytes() : refused_bytes();
        CRUCIBLE_FATAL_INVARIANT(held.append(map_a_range(bytes, os::ReserveAlignment::huge_page)).is_ok());
    }
    while (held.take_last().is_some()) {}
}

void a_refused_range_does_not_stop_the_tries(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        RefusedThread const refused = run_with_refusals<&end_refused_ranges_first>();
        refuse_unmaps_of(refused_bytes());
        CRUCIBLE_TEST_ASSERT(test, has_counts(2 * os::kTriesOfOneEnd, 0));
        // Two ends try each range one time, and the end that meets only refusals goes on behind them.
        end_an_owner();
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(os::kTriesOfOneEnd, 0));
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(os::kTriesOfOneEnd, 0));
    });
    if (has_run) pass(test, "  a_refused_range_does_not_stop_the_tries: PASSED\n");
}

// An owner maps a range, and then the older owner ends, as in a queue.  The ranges start at a page, so the kernel
// puts them side by side.
constexpr std::uint32_t kTurnsOfQueue = 300;
void run_a_queue() noexcept {
    ::fixy::Option<os::Reservation> older = ::fixy::some(map_a_range(refused_bytes(), os::ReserveAlignment::page));
    for (std::uint32_t turn = 0; turn < kTurnsOfQueue; ++turn) {
        ::fixy::Option<os::Reservation> newer = ::fixy::some(map_a_range(refused_bytes(), os::ReserveAlignment::page));
        older = std::move(newer);
    }
    older = ::fixy::none;
    os::RangeEndCounts const counts = os::range_end_counts();
    CRUCIBLE_FATAL_INVARIANT(counts.waiting != 0 && counts.waiting < kMemoryPlaces);
    CRUCIBLE_FATAL_INVARIANT(counts.lost == 0 && counts.kept_frames == 0);
    TestRunnerCtx const test = context_of_test();
    CRUCIBLE_TEST_ASSERT(test, !has_frames(test, last_first_byte.load_acquire()));
}

void a_queue_of_owners_loses_no_range(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        RefusedThread const refused = run_with_refusals<&run_a_queue>();
        for (std::uint32_t end = 0; end <= os::kWaitingRanges / os::kTriesOfOneEnd; ++end)
            end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(0, 0) && !is_mapped(test, last_first_byte.load_acquire()));
    });
    if (has_run) pass(test, "  a_queue_of_owners_loses_no_range: PASSED\n");
}

// Fills the places of memory, and then ends one map that can hold a file.  The spacer takes the addresses below the
// ranges, so the map touches none of them.
void end_past_the_places() noexcept {
    end_reservations<kMemoryPlaces>();
    os::Reservation const spacer = os::reserve(core::ByteCount{std::size_t{64} << 20}, os::ReserveAlignment::page)
                                       .expect("the host gives address space");
    end_an_owned_map();
}

void a_file_range_finds_a_place(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        RefusedThread const refused = run_with_refusals<&end_past_the_places>();
        CRUCIBLE_TEST_ASSERT(test, has_counts(kMemoryPlaces + 1, 0));
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(kMemoryPlaces + 1 - os::kTriesOfOneEnd, 0));
    });
    if (has_run) pass(test, "  a_file_range_finds_a_place: PASSED\n");
}

// The places of a table alone, whose ranges name no memory of the process.
void each_kind_of_range_has_its_places(TestRunnerCtx const& test) {
    using Table = os::RangeTable<3, 1>;
    auto const keep = [](Table& table, std::uint64_t number, os::RangeBacking backing) noexcept {
        std::uint64_t const first = (2 * number + 1) * os::kWaitingPageBytes;
        table.keep(os::WaitingRange::of(first, os::kWaitingPageBytes), backing, [](os::WaitingRange) noexcept {});
    };
    Table of_files{};
    for (std::uint64_t number = 0; number < 4; ++number)
        keep(of_files, number, os::RangeBacking::may_be_file);
    CRUCIBLE_TEST_ASSERT(test, of_files.count_waiting() == 3 && of_files.lost() == 1);
    Table of_memory{};
    for (std::uint64_t number = 0; number < 4; ++number)
        keep(of_memory, number, os::RangeBacking::memory);
    CRUCIBLE_TEST_ASSERT(test, of_memory.count_waiting() == 2 && of_memory.lost() == 2);
    pass(test, "  each_kind_of_range_has_its_places: PASSED\n");
}

// The bytes of a range that no word of the table can name: 1 TiB more than the bytes that the filter refuses, so the
// low 32 bits are the ones of the filter.
[[nodiscard]] core::ByteCount bytes_past_a_word() noexcept {
    return core::checked_add(core::ByteCount{std::size_t{1} << 40}, refused_bytes()).expect("the bytes fit an address");
}

void a_range_that_no_word_names_is_lost(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        RefusedThread const refused = run_with_refusals<[] noexcept {
            os::Reservation const range =
                os::reserve(bytes_past_a_word(), os::ReserveAlignment::page).expect("the host gives address space");
            last_first_byte.store_release(range.address_of(range.whole()));
        }>();
        CRUCIBLE_TEST_ASSERT(test, has_counts(0, 1) && is_mapped(test, last_first_byte.load_acquire()));
    });
    if (has_run) pass(test, "  a_range_that_no_word_names_is_lost: PASSED\n");
}

// The first byte of the range of kMarkedBytes and more, which ends before a small one.
constinit core::Atomic<std::uint64_t> long_first_byte{0};

void the_ranges_that_wait_share_the_marks(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        RefusedThread const refused = run_with_refusals<[] noexcept {
            core::ByteCount const bytes =
                core::checked_add(os::kMarkedBytes, refused_bytes()).expect("the bytes fit an address");
            refuse_unmaps_of(bytes);
            end_a_reservation(bytes);
            long_first_byte.store_release(last_first_byte.load_acquire());
            end_a_reservation(refused_bytes());
        }>();
        std::uint64_t const long_first = long_first_byte.load_acquire();
        std::uint64_t const first = last_first_byte.load_acquire();
        CRUCIBLE_TEST_ASSERT(test, has_counts(2, 0) && !has_frames(test, long_first) && !has_frames(test, first));
        // The long range has each mark, so a late read of the small one gives zero.
        CRUCIBLE_TEST_ASSERT(test, reads_zero_late(test, long_first) == !has_marks() && reads_zero_late(test, first));
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(0, 0));
        // No range waited, so the next one has marks again.
        RefusedThread const next_refused = run_with_refusals<&end_reservations<1>>();
        CRUCIBLE_TEST_ASSERT(test, reads_zero_late(test, last_first_byte.load_acquire()) == !has_marks());
    });
    if (has_run) pass(test, "  the_ranges_that_wait_share_the_marks: PASSED\n");
}

// Runs body in a child, which ends with a fatal text that holds expected.
template <class Body>
[[nodiscard]] bool dies_in_a_child(TestRunnerCtx const& test, ::fixy::TextView expected, Body const& body) {
    fp::Child child = fp::spawn_child(test, body).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) return false;
    require_death(test, report, expected);
    return true;
}

void each_other_error_ends_the_process(TestRunnerCtx const& test) {
    bool const has_run = dies_in_a_child(test, "PageSource: the kernel refused the unmap",
                                         [] noexcept {
                                             answer_unmaps(refused_bytes(), os::Errno::einval);
                                             end_a_reservation(refused_bytes());
                                         })
                      && dies_in_a_child(test, "RangeEnd: the kernel refused the unmap", [] noexcept {
                             RefusedThread const refused = run_with_refusals<&end_reservations<1>>();
                             answer_unmaps(refused_bytes(), os::Errno::einval);
                             end_an_owner();
                         });
    if (has_run) pass(test, "  each_other_error_ends_the_process: PASSED\n");
}

void a_full_table_loses_a_range(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        RefusedThread const refused = run_with_refusals<&end_reservations<kMemoryPlaces + 3>>();
        CRUCIBLE_TEST_ASSERT(test, has_counts(kMemoryPlaces, 3));
        for (std::uint32_t end = 0; end < kMemoryPlaces / os::kTriesOfOneEnd; ++end)
            end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(0, 3));
        // The last range is one of the lost ones, and it stays mapped.
        RefusedThread const next_refused = run_with_refusals<&end_reservations<1>>();
        CRUCIBLE_TEST_ASSERT(test, has_counts(1, 3));
    });
    if (has_run) pass(test, "  a_full_table_loses_a_range: PASSED\n");
}

// Refuses the access to the usable bytes of a region on the calling thread.
void refuse_the_access(core::ByteCount usable) noexcept {
    bool const is_filtered = ::crucible::test::filter_call(
        {.call = ::crucible::test::FilteredSyscall::mprotect,
         .argument = ::crucible::test::CallArgument::second,
         .value = ::fixy::narrow<std::uint32_t>(usable.raw()).expect("a region of the test fits in 32 bits"),
         .error = ::fixy::some(os::Errno::enomem)});
    if (!is_filtered) fp::exit_now(context_of_test(), kNoFilter);
}

// Maps a region through Map on a thread whose access and whose unmap of the total the kernel refuses.
constexpr core::ByteCount kUsable{5 * os::kGuardBytes};
template <std::size_t Total, auto Map>
[[nodiscard]] bool keeps_a_region_with_no_access(TestRunnerCtx const& test) {
    return runs_in_a_child(test, [&test] noexcept {
        RefusedThread const refused = run_with_refusals<[] noexcept {
            refuse_the_access(kUsable);
            refuse_unmaps_of(core::ByteCount{Total});
            CRUCIBLE_FATAL_INVARIANT(Map(kUsable).is_err());
        }>();
        CRUCIBLE_TEST_ASSERT(test, has_counts(1, 0));
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(0, 0));
    });
}

void a_region_with_no_access_waits(TestRunnerCtx const& test) {
    // The guarded region has one guard, and the fenced region has two.
    bool const has_run = keeps_a_region_with_no_access<6 * os::kGuardBytes, &os::map_guarded_region>(test)
                      && keeps_a_region_with_no_access<7 * os::kGuardBytes, &os::map_fenced_region>(test);
    if (has_run) pass(test, "  a_region_with_no_access_waits: PASSED\n");
}

// One thread ends ranges with refusals, while another one ends ranges of the same size that the kernel unmaps.
constexpr std::uint32_t kEndsSideBySide = 300;

void two_threads_end_ranges_side_by_side(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        ::fixy::BgLoadCtx const bg{eff::testing::bg()};
        ::fixy::thread::run_joined(
            bg, ::fixy::thread::ThreadOptions{},
            [] noexcept {
                refuse_unmaps_of(refused_bytes());
                end_reservations<kEndsSideBySide>();
            },
            [] noexcept { end_reservations<kEndsSideBySide>(); })
            .expect("the host starts the threads of the test");
        for (std::uint32_t end = 0; end <= os::kWaitingRanges / os::kTriesOfOneEnd; ++end)
            end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, os::range_end_counts().waiting == 0 && os::range_end_counts().kept_frames == 0);
        CRUCIBLE_TEST_ASSERT(test, os::range_end_counts().lost < kEndsSideBySide);
    });
    if (has_run) pass(test, "  two_threads_end_ranges_side_by_side: PASSED\n");
}

void a_child_empties_its_own_table(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        RefusedThread const refused = run_with_refusals<&end_reservations<3>>();
        std::uint64_t const first = last_first_byte.load_acquire();
        fp::Child child = fp::spawn_child(test, [&test, first] noexcept {
                              CRUCIBLE_TEST_ASSERT(test, has_counts(3, 0) && is_mapped(test, first));
                              end_an_owner();
                              CRUCIBLE_TEST_ASSERT(test, has_counts(0, 0) && !is_mapped(test, first));
                          }).expect("the test starts a child");
        require_clean_exit(test, fp::wait(std::move(child)).expect("the test waits for its child"));
        CRUCIBLE_TEST_ASSERT(test, has_counts(3, 0) && is_mapped(test, first));
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(0, 0));
    });
    if (has_run) pass(test, "  a_child_empties_its_own_table: PASSED\n");
}

// A sanitizer maps memory of its own at each time, and it ends the process when it gets none.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool kHasSanitizer = true;
#else
constexpr bool kHasSanitizer = false;
#endif

// The owners of the real limit.
struct ArenaOwner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Arena final {
        static consteval core::ByteCount epoch_budget() noexcept { return core::ByteCount{std::size_t{1} << 20}; }
    };
    // The mint commits the whole budget, so the range has one kind of access.
    alloc::EpochArena<Arena> arena =
        alloc::mint_epoch_arena<Arena>(core::Quantity<core::unit::Byte, std::size_t>{std::size_t{1} << 20});
};
struct RingRecord {
    ::fixy::FixedArray<std::uint64_t, 4> words{};
};
struct RingOwner {};
struct ForkCells {
    core::Atomic<std::uint64_t> cell{};
};

// The owners of one kind side by side.
template <class Owner>
struct SevenOwners final {
    ::fixy::FixedArray<Owner, 3> left;
    ::fixy::Option<Owner> middle;
    ::fixy::FixedArray<Owner, 3> right;
};

// Maps pages until the process has its most mappings, and gives the range that holds them.  Each second page of the
// range gets access, so it is a mapping of its own.  Complexity: linear in vm.max_map_count.
[[nodiscard]] os::Reservation fill_the_mappings() noexcept {
    constexpr std::size_t kPages = std::size_t{1} << 23;
    core::ByteCount const page = os::host_page_bytes();
    auto const bytes_of_pages = [page](std::size_t pages) noexcept {
        return core::bytes_of(core::ElementCount{pages}, page).expect("the pages fit an address");
    };
    os::Reservation filler =
        os::reserve(bytes_of_pages(kPages), os::ReserveAlignment::page).expect("the host gives address space");
    for (std::size_t at = 1; at < kPages; at += 2) {
        os::ReservedRange const one = filler.range(core::side_as<os::side::RangeStart>(bytes_of_pages(at)), page)
                                          .expect("the page lies in the range");
        if (filler.commit(one).is_err()) return filler;
    }
    core::fatal("vm.max_map_count of this host is more than the pages of the test");
}

template <class Make>
[[nodiscard]] SevenOwners<std::invoke_result_t<Make const&>> make_seven(Make const& make) noexcept {
    return {{make(), make(), make()}, ::fixy::some(make()), {make(), make(), make()}};
}

// Ends the middle one of each seven owners at the most mappings, and each range then waits.  The end of the filler
// frees the mappings, and it tries the first ranges.
template <class Brand>
void run_each_owner(TestRunnerCtx const& test, perm::Permission<PageTag, Brand> const& owner) noexcept {
    core::Alloc const allocation = eff::testing::test().alloc;
    constexpr core::ByteCount kBytes{std::size_t{1} << 20};
    auto with_access = make_seven([] noexcept {
        return os::reserve_read_write(kBytes, os::ReserveAlignment::page).expect("the host maps a range");
    });
    auto with_no_access = make_seven(
        [] noexcept { return os::reserve(kBytes, os::ReserveAlignment::page).expect("the host maps a range"); });
    auto rows = make_seven(
        [] noexcept { return ::foundation::mint_slot_rows<std::uint64_t, 512>().expect("the host maps the rows"); });
    auto arenas = make_seven([allocation] noexcept { return core::mint_box<ArenaOwner>(allocation); });
    auto rings = make_seven([allocation] noexcept {
        return alloc::mint_reserved_ring<RingRecord, RingOwner>(allocation, alloc::RingRecords{1 << 15},
                                                                alloc::RingRecords{1 << 12})
            .expect("the host maps a ring");
    });
    auto boxes = make_seven([allocation] noexcept {
        return os::map_wipe_on_fork_box<ForkCells>(allocation).expect("the host maps a box");
    });
    auto registries = make_seven([] noexcept {
        return alloc::reserve_span_registry(core::ElementCount{4096}).expect("the host maps a registry");
    });
    using OwnedMap = decltype(map_owned(owner, kBytes));
    SevenOwners<OwnedMap> maps{{map_owned(owner, kBytes), map_owned(owner, kBytes), map_owned(owner, kBytes)},
                               ::fixy::some(map_owned(owner, kBytes)),
                               {map_owned(owner, kBytes), map_owned(owner, kBytes), map_owned(owner, kBytes)}};

    ::fixy::Option<os::Reservation> filler = ::fixy::some(fill_the_mappings());
    std::uint32_t kinds = 0;
    auto const end_middle = [&test, &kinds](auto& owners) noexcept {
        owners.middle = ::fixy::none;
        CRUCIBLE_TEST_ASSERT(test, has_counts(++kinds, 0));
    };
    end_middle(with_access);
    end_middle(with_no_access);
    end_middle(rows);
    end_middle(arenas);
    end_middle(rings);
    end_middle(boxes);
    end_middle(registries);
    end_middle(maps);
    filler = ::fixy::none;
    CRUCIBLE_TEST_ASSERT(test, has_counts(kinds - os::kTriesOfOneEnd, 0));
    end_an_owner();
    CRUCIBLE_TEST_ASSERT(test, has_counts(kinds - 2 * os::kTriesOfOneEnd, 0));
}

void each_owner_ends_at_the_most_mappings(TestRunnerCtx const& test) {
    if constexpr (kHasSanitizer) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] a sanitizer ends the process at a refused mapping\n");
    } else {
        fp::Child child = fp::spawn_child(test, [&test] noexcept {
                              auto owner = perm::mint_permission_root<PageTag>();
                              run_each_owner(test, owner);
                              ::foundation::linear::drop(std::move(owner));
                          }).expect("the test starts a child");
        require_clean_exit(test, fp::wait(std::move(child)).expect("the test waits for its child"));
        pass(test, "  each_owner_ends_at_the_most_mappings: PASSED\n");
    }
}

}  // namespace

int main() {
    TestRunnerCtx const test = context_of_test();
    a_refused_end_keeps_the_range(test);
    an_end_tries_some_ranges(test);
    a_refused_range_does_not_stop_the_tries(test);
    a_queue_of_owners_loses_no_range(test);
    a_file_range_finds_a_place(test);
    each_kind_of_range_has_its_places(test);
    a_full_table_loses_a_range(test);
    a_range_that_no_word_names_is_lost(test);
    the_ranges_that_wait_share_the_marks(test);
    a_region_with_no_access_waits(test);
    each_other_error_ends_the_process(test);
    two_threads_end_ranges_side_by_side(test);
    a_child_empties_its_own_table(test);
    each_owner_ends_at_the_most_mappings(test);
    pass(test, "test_os_range_end: PASSED\n");
    return 0;
}
