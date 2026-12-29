// The end of a range whose unmap the kernel refuses (foundation/os/RangeEnd.h).
//
// The kernel refuses an unmap inside one mapping with enomem while the process has its most mappings.  In most
// cases here, a filter of the system calls gives this error on one thread, for each unmap of kRefusedPages pages.
// Each other thread unmaps as before, so an end of the main thread tries the ranges that wait.  Each case runs in a
// child, which starts with an empty table.
//
//   - The end of a reservation goes on, and its range waits.  A late read of the range faults on a kernel with
//     guard marks, and it gives zero on an older one.  The next end of a different owner unmaps the range.
//   - An end tries at most kTriesOfOneEnd ranges, first the ones that can hold a file.
//   - A full table loses a range and counts it, and the process goes on.
//   - A guarded region and a fenced region whose access the kernel refuses give their error, and their range waits.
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
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// The pages of each range whose unmap the filter refuses.  No other map of the test has this size.
constexpr std::size_t kRefusedPages = 37;
constexpr std::uint32_t kMemoryPlaces = os::kWaitingRanges - os::kFilePlaces;

// The exit codes of a child: a host that refuses a filter, and a late read that gave zero.
constexpr std::uint8_t kNoFilter = 4;
constexpr std::uint8_t kReadZero = 5;

[[nodiscard]] TestRunnerCtx context_of_test() noexcept { return TestRunnerCtx{eff::testing::test()}; }

[[nodiscard]] core::ByteCount refused_bytes() noexcept {
    return core::ByteCount{kRefusedPages * os::host_page_bytes().raw()};
}

// The first byte of the last range that a thread with refusals ended.
constinit core::Atomic<std::uint64_t> last_first_byte{0};

// Refuses each unmap of refused_bytes() by the calling thread from now on.
void refuse_unmaps() noexcept {
    bool const is_filtered = ::crucible::test::filter_call(
        {.call = ::crucible::test::FilteredSyscall::munmap,
         .argument = ::crucible::test::CallArgument::second,
         .value = ::fixy::narrow<std::uint32_t>(refused_bytes().raw()).expect("some pages fit in 32 bits"),
         .error = ::fixy::some(os::Errno::enomem)});
    if (!is_filtered) fp::exit_now(context_of_test(), kNoFilter);
}

// Ends a reservation of the bytes, whose first page the owner wrote.
void end_a_reservation(core::ByteCount bytes) noexcept {
    os::Reservation reservation =
        os::reserve_read_write(bytes, os::ReserveAlignment::page).expect("the host maps some pages");
    os::CommittedRange const whole = reservation.commit(reservation.whole()).expect("the pages have access");
    *reservation.bytes_of(whole).get(0).expect("the range has a byte") = std::uint8_t{0x37};
    last_first_byte.store_release(reservation.address_of(reservation.whole()));
}

// An end whose unmap works, so it tries the ranges that wait.
void end_an_owner() noexcept { end_a_reservation(os::host_page_bytes()); }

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

// Runs Body on a thread of its own, after a filter that refuses the unmaps of that thread.
template <auto Body>
void run_with_refusals() noexcept {
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
        refuse_unmaps();
        Body();
    }).expect("the host starts the thread of the test");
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

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[late-read]: a read through the address of an ended owner, as a stale pointer makes it")
namespace {
[[nodiscard]] std::uint8_t read_late(std::uint64_t address) noexcept {
    return *__builtin_bit_cast(std::uint8_t const volatile*, address);
}
}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

void a_refused_end_keeps_the_range(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        run_with_refusals<&end_reservations<1>>();
        std::uint64_t const first = last_first_byte.load_acquire();
        CRUCIBLE_TEST_ASSERT(test, has_counts(1, 0) && is_mapped(test, first));
        fp::Child reader = fp::spawn_child(test, [&test, first] noexcept {
                               if (read_late(first) == 0) fp::exit_now(test, kReadZero);
                           }).expect("the test starts a child");
        bool const has_marks =
            os::judge_flag(os::KernelFlag::advise_guard_install, os::running_kernel()) == os::FlagVerdict::admitted;
        fp::ChildReport const report = fp::wait(std::move(reader)).expect("the test waits for its child");
        // A fault ends the child with a signal, or with the exit code of a sanitizer.
        CRUCIBLE_TEST_ASSERT(test, !report.is_exit_with(0) && report.is_exit_with(kReadZero) == !has_marks);
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(0, 0) && !is_mapped(test, first));
    });
    if (has_run) pass(test, "  a_refused_end_keeps_the_range: PASSED\n");
}

void an_end_tries_some_ranges(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        run_with_refusals<&end_reservations<2 * os::kTriesOfOneEnd + 1>>();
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

// Fills the places of memory, and then ends one map that can hold a file and one more reservation.
void end_past_the_places() noexcept {
    end_reservations<kMemoryPlaces>();
    end_an_owned_map();
}

void a_file_range_goes_first(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        run_with_refusals<&end_past_the_places>();
        // The owned map found a place of its own beside the full places of memory.
        CRUCIBLE_TEST_ASSERT(test, has_counts(kMemoryPlaces + 1, 0));
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(kMemoryPlaces + 1 - os::kTriesOfOneEnd, 0));
        // The place of the file is empty, so eight more such ranges find each a place.
        run_with_refusals<[] noexcept {
            for (std::size_t index = 0; index < os::kFilePlaces; ++index)
                end_an_owned_map();
        }>();
        CRUCIBLE_TEST_ASSERT(test, has_counts(kMemoryPlaces + 1 - os::kTriesOfOneEnd + os::kFilePlaces, 0));
    });
    if (has_run) pass(test, "  a_file_range_goes_first: PASSED\n");
}

void a_full_table_loses_a_range(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        run_with_refusals<&end_reservations<kMemoryPlaces + 3>>();
        CRUCIBLE_TEST_ASSERT(test, has_counts(kMemoryPlaces, 3));
        for (std::uint32_t end = 0; end < kMemoryPlaces / os::kTriesOfOneEnd; ++end)
            end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(0, 3));
        // The last range is one of the lost ones, and it stays mapped.
        run_with_refusals<&end_reservations<1>>();
        CRUCIBLE_TEST_ASSERT(test, has_counts(1, 3));
    });
    if (has_run) pass(test, "  a_full_table_loses_a_range: PASSED\n");
}

// The usable bytes of a region with a total of refused_bytes(), whose access a second filter refuses.
void refuse_the_access(core::ByteCount usable) noexcept {
    bool const is_filtered = ::crucible::test::filter_call(
        {.call = ::crucible::test::FilteredSyscall::mprotect,
         .argument = ::crucible::test::CallArgument::second,
         .value = ::fixy::narrow<std::uint32_t>(usable.raw()).expect("a region of the test fits in 32 bits"),
         .error = ::fixy::some(os::Errno::enomem)});
    if (!is_filtered) fp::exit_now(context_of_test(), kNoFilter);
}

// Refuses the unmaps of total bytes by the calling thread.
void refuse_unmaps_of(core::ByteCount total) noexcept {
    bool const is_filtered = ::crucible::test::filter_call(
        {.call = ::crucible::test::FilteredSyscall::munmap,
         .argument = ::crucible::test::CallArgument::second,
         .value = ::fixy::narrow<std::uint32_t>(total.raw()).expect("a region of the test fits in 32 bits"),
         .error = ::fixy::some(os::Errno::enomem)});
    if (!is_filtered) fp::exit_now(context_of_test(), kNoFilter);
}

void a_region_with_no_access_waits(TestRunnerCtx const& test) {
    bool const has_run = runs_in_a_child(test, [&test] noexcept {
        run_with_refusals<[] noexcept {
            constexpr core::ByteCount kUsable{5 * os::kGuardBytes};
            refuse_the_access(kUsable);
            // The guarded region has one guard, and the fenced region has two.
            refuse_unmaps_of(core::ByteCount{6 * os::kGuardBytes});
            refuse_unmaps_of(core::ByteCount{7 * os::kGuardBytes});
            CRUCIBLE_FATAL_INVARIANT(os::map_guarded_region(kUsable).is_err());
            CRUCIBLE_FATAL_INVARIANT(os::range_end_counts().waiting == 1);
            CRUCIBLE_FATAL_INVARIANT(os::map_fenced_region(kUsable).is_err());
            CRUCIBLE_FATAL_INVARIANT(os::range_end_counts().waiting == 2);
        }>();
        end_an_owner();
        CRUCIBLE_TEST_ASSERT(test, has_counts(0, 0));
    });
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
                refuse_unmaps();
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
        run_with_refusals<&end_reservations<3>>();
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
    a_file_range_goes_first(test);
    a_full_table_loses_a_range(test);
    a_region_with_no_access_waits(test);
    two_threads_end_ranges_side_by_side(test);
    a_child_empties_its_own_table(test);
    each_owner_ends_at_the_most_mappings(test);
    pass(test, "test_os_range_end: PASSED\n");
    return 0;
}
