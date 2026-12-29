// Each range of the table of foundation/os/RangeEnd.h is unmapped at most one time, and no
// range is forgotten in silence, in each execution of some small programs.
//
// A range here has three plain words: the count of its tries, the count of its unmaps and the
// owner of its addresses.  Only the thread with the range in its hand writes them.  So two threads
// that have one range at one time are a data race.  The kernel of a program refuses the first try
// of a range, and it takes a later one.  An unmap gives the addresses to somebody else.  The advice
// that takes the frames back writes the owner too, so an advice after that unmap is a race.
//
// The threads of a program keep a range or try the ranges again, as the ends of some owners do
// side by side.  In some programs the ranges lie side by side, so the table joins them, and in the
// others they have gaps.  After the threads, each range is unmapped, or it is in the table, or the
// table counts it as lost.  When a range is in the table, the flag of the table is up, so a later
// end finds it.  Some later tries then empty the table.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/core/Atomic.h>
#include <foundation/os/RangeEnd.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace core = ::foundation::core;
namespace os = ::foundation::os;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using os::RangeBacking;
using os::WaitingRange;

// The ranges of a program.
constexpr std::uint32_t kRanges = 3;
using RangeIndex = ::fixy::Index<kRanges>;

[[nodiscard]] RangeIndex index_of(std::uint32_t raw) noexcept {
    return RangeIndex::check(raw).expect("a program names a range below kRanges");
}

// Where the ranges of a program lie.  Each one has one page.
enum class Layout : std::uint8_t {
    side_by_side,
    with_gaps
};

[[nodiscard]] constexpr std::uint32_t pages_between(Layout layout) noexcept {
    return layout == Layout::side_by_side ? 1 : 2;
}

// The word of the range of a number.
[[nodiscard]] WaitingRange word_of(std::uint32_t raw, Layout layout = Layout::side_by_side) noexcept {
    std::uint64_t const page = std::uint64_t{raw} * pages_between(layout) + 1;
    return WaitingRange::of(page * os::kWaitingPageBytes, os::kWaitingPageBytes);
}
[[nodiscard]] std::uint32_t number_of(WaitingRange range, Layout layout = Layout::side_by_side) noexcept {
    return ::fixy::narrow<std::uint32_t>((range.first() / os::kWaitingPageBytes - 1) / pages_between(layout))
        .expect("a program has few ranges");
}

// The owner of the addresses of a range.
enum class PageOwner : std::uint8_t {
    ended_owner,
    table,
    somebody_else
};

// A table of a program with its ranges.
template <std::size_t Places, std::size_t FilePlaces, Layout Where>
struct Process final {
    os::RangeTable<Places, FilePlaces> table{};
    ::fixy::FixedArray<std::uint32_t, kRanges> tries{};
    ::fixy::FixedArray<std::uint32_t, kRanges> unmaps{};
    ::fixy::FixedArray<PageOwner, kRanges> owners{};

    // Calls use with the number of each page of a range, which the table can have joined.
    template <class Use>
    static void for_each_page(WaitingRange range, Use const& use) noexcept {
        std::uint32_t const first = number_of(range, Where);
        std::uint32_t const pages =
            ::fixy::narrow<std::uint32_t>(range.bytes() / os::kWaitingPageBytes).expect("a program has few pages");
        for (std::uint32_t page = 0; page < pages; ++page)
            use(index_of(first + page));
    }

    // The unmap of the kernel, which refuses the first try of each range.
    [[nodiscard]] bool unmap(WaitingRange range) noexcept {
        bool is_refused = false;
        for_each_page(range, [this, &is_refused](RangeIndex page) noexcept {
            std::uint32_t const before = tries.at(page);
            tries.set(page, before + 1);
            is_refused = is_refused || before == 0;
        });
        if (is_refused) return false;
        for_each_page(range, [this](RangeIndex page) noexcept {
            unmaps.set(page, unmaps.at(page) + 1);
            owners.set(page, PageOwner::somebody_else);
        });
        return true;
    }

    // The end of an owner whose unmap the kernel refused, and the end of one whose unmap worked.
    void keep(std::uint32_t raw, RangeBacking backing) noexcept {
        table.keep(word_of(raw, Where), backing, [this](WaitingRange range) noexcept {
            for_each_page(range, [this](RangeIndex page) noexcept { owners.set(page, PageOwner::table); });
        });
    }
    void try_again() noexcept {
        if (!table.has_range()) return;
        table.try_again([this](WaitingRange range) noexcept { return unmap(range); });
    }

    [[nodiscard]] std::uint32_t count_unmaps() const noexcept {
        std::uint32_t count = 0;
        for (RangeIndex const range : ::fixy::IndexRange<kRanges>{})
            count += unmaps.at(range);
        return count;
    }

    // What holds after the threads of a program with a count of ranges, and after the later ends.  A
    // table can lose a range only where the ranges have gaps, so one lost range is one page.
    void check(model::Run run, std::uint32_t ranges) noexcept {
        for (RangeIndex const range : ::fixy::IndexRange<kRanges>{})
            run.require(unmaps.at(range) <= 1, "a range was unmapped two times");
        std::uint32_t const waiting = table.count_waiting();
        if constexpr (Where == Layout::with_gaps)
            run.require(count_unmaps() + waiting + table.lost() == ranges, "a range is nowhere");
        else
            run.require(table.lost() == 0, "a range is lost beside a range that it touches");
        run.require(waiting == 0 || table.has_range(), "a range waits and the flag of the table is down");
        // Each range is refused at most one time, and an end tries more than one range.
        for (std::uint32_t turn = 0; turn < 2 * kRanges; ++turn)
            try_again();
        run.require(table.count_waiting() == 0 && !table.has_range(), "the later ends did not empty the table");
        run.require(count_unmaps() + table.lost() == ranges, "a range is lost with no count");
    }
};

// An end that keeps a range, beside two ends that try the ranges.  With OneWaits, a range is in the
// table before the threads start.
template <bool OneWaits, Layout Where>
void run_keep_beside_two_tries(model::Run run) noexcept {
    Process<2, 0, Where> process{};
    if constexpr (OneWaits) process.keep(1, RangeBacking::memory);
    run.threads([&]() noexcept { process.keep(0, RangeBacking::memory); }, [&]() noexcept { process.try_again(); },
                [&]() noexcept { process.try_again(); });
    process.check(run, OneWaits ? 2 : 1);
}

// Two ends that keep a range, beside one that tries the ranges, with a range in the table.  With gaps,
// the table has room for two of the three, so one of them can be lost.
template <std::size_t Places, Layout Where>
void run_two_keeps_beside_a_try(model::Run run) noexcept {
    Process<Places, 0, Where> process{};
    process.keep(2, RangeBacking::memory);
    run.threads([&]() noexcept { process.keep(0, RangeBacking::memory); },
                [&]() noexcept { process.keep(1, RangeBacking::memory); }, [&]() noexcept { process.try_again(); });
    process.check(run, 3);
}

// Two ends that keep a range, beside two that try the ranges.
void run_two_keeps_beside_two_tries(model::Run run) noexcept {
    Process<2, 0, Layout::with_gaps> process{};
    run.threads([&]() noexcept { process.keep(0, RangeBacking::memory); },
                [&]() noexcept { process.keep(1, RangeBacking::memory); }, [&]() noexcept { process.try_again(); },
                [&]() noexcept { process.try_again(); });
    process.check(run, 2);
}

// An end whose range lies between two ranges that wait, beside one that tries the ranges.  The join
// makes one range of the three, or of the ones that the try leaves.
void run_join_of_both_neighbors(model::Run run) noexcept {
    Process<3, 0, Layout::side_by_side> process{};
    process.keep(0, RangeBacking::memory);
    process.keep(2, RangeBacking::memory);
    run.threads([&]() noexcept { process.keep(1, RangeBacking::memory); }, [&]() noexcept { process.try_again(); });
    process.check(run, 3);
}

// A range of a file and one of memory, each with a place of its own, beside two ends that try them.
void run_file_beside_memory(model::Run run) noexcept {
    Process<2, 1, Layout::with_gaps> process{};
    process.keep(0, RangeBacking::may_be_file);
    run.threads([&]() noexcept { process.keep(1, RangeBacking::memory); }, [&]() noexcept { process.try_again(); },
                [&]() noexcept { process.try_again(); });
    process.check(run, 2);
}

// A table whose try reads the word, unmaps the range and then clears the place.  Two threads read one
// word, and both unmap the range.
void run_unmap_before_the_exchange(model::Run run) noexcept {
    core::Atomic<WaitingRange> place{word_of(0)};
    ::fixy::FixedArray<std::uint32_t, kRanges> unmaps{};
    auto const try_range = [&]() noexcept {
        WaitingRange const range = place.load_acquire();
        if (range.is_none()) return;
        RangeIndex const index = index_of(number_of(range));
        unmaps.set(index, unmaps.at(index) + 1);
        place.store_release(WaitingRange{});
    };
    run.threads([&]() noexcept { try_range(); }, [&]() noexcept { try_range(); });
    run.require(unmaps.at(index_of(0)) == 1, "a range was unmapped two times");
}

// A table whose try takes the flag down after its walk.  A range that comes in behind the walk then
// waits with the flag down.
void run_flag_after_the_walk(model::Run run) noexcept {
    core::Atomic<WaitingRange> place{};
    core::Atomic<std::uint32_t> has_range{0};
    run.threads(
        [&]() noexcept {
            place.store_release(word_of(0));
            has_range.store_release(1);
        },
        [&]() noexcept {
            static_cast<void>(place.exchange_acq_rel(WaitingRange{}));
            has_range.store_release(0);
        });
    run.require(place.load_acquire().is_none() || has_range.load_acquire() == 1,
                "a range waits and the flag of the table is down");
}

// A table whose ends raise the flag with a store.  The third thread takes the flag of the second one down
// and does not see the word of the first one.
void run_flag_with_a_store(model::Run run) noexcept {
    core::Atomic<WaitingRange> first{};
    core::Atomic<WaitingRange> second{};
    core::Atomic<std::uint32_t> has_range{0};
    auto const keep = [&](core::Atomic<WaitingRange>& place, std::uint32_t raw) noexcept {
        place.store_release(word_of(raw));
        has_range.store_release(1);
    };
    run.threads([&]() noexcept { keep(first, 0); }, [&]() noexcept { keep(second, 1); },
                [&]() noexcept {
                    if (has_range.exchange_acq_rel(0) == 0) return;
                    if (!first.load_acquire().is_none()) static_cast<void>(first.exchange_acq_rel(WaitingRange{}));
                    if (!second.load_acquire().is_none()) static_cast<void>(second.exchange_acq_rel(WaitingRange{}));
                });
    bool const is_empty = first.load_acquire().is_none() && second.load_acquire().is_none();
    run.require(is_empty || has_range.load_acquire() == 1, "a range waits and the flag of the table is down");
}

// A table whose keep writes the word before the frames go back.  The other thread unmaps the range, and the
// advice then meets the map of somebody else.
void run_frames_after_the_word(model::Run run) noexcept {
    core::Atomic<WaitingRange> place{};
    PageOwner owner = PageOwner::ended_owner;
    run.threads(
        [&]() noexcept {
            place.store_release(word_of(0));
            owner = PageOwner::table;
        },
        [&]() noexcept {
            if (!place.exchange_acq_rel(WaitingRange{}).is_none()) owner = PageOwner::somebody_else;
        });
}

// A table whose join leaves the word of the neighbor in its place.  Two words then name the page of the
// neighbor, and both are unmapped.
void run_join_that_leaves_the_neighbor(model::Run run) noexcept {
    core::Atomic<WaitingRange> neighbor{word_of(1)};
    core::Atomic<WaitingRange> place{};
    ::fixy::FixedArray<std::uint32_t, kRanges> unmaps{};
    run.threads([&]() noexcept { place.store_release(word_of(0).joined_with(neighbor.load_acquire())); });
    for (WaitingRange const range :
         ::fixy::FixedArray<WaitingRange, 2>{neighbor.load_acquire(), place.load_acquire()}) {
        Process<1, 0, Layout::side_by_side>::for_each_page(
            range, [&unmaps](RangeIndex page) noexcept { unmaps.set(page, unmaps.at(page) + 1); });
    }
    run.require(unmaps.at(index_of(1)) == 1, "a range was unmapped two times");
}

void run_each_program(model::Run run) noexcept {
    switch (run.pick(3)) {
        case 0:
            return run_keep_beside_two_tries<false, Layout::with_gaps>(run);
        case 1:
            return run_two_keeps_beside_a_try<2, Layout::with_gaps>(run);
        default:
            return run_join_of_both_neighbors(run);
    }
}

// The orders of RangeEnd.h that no program here needs.  The ones that the table needs are the
// release of the swap that puts a range into a place and the acquire of the exchange that takes it,
// which give the range from one thread to the next, and the release of a raise of the flag with the
// acquire of the exchange that takes the flag down.  The reasons for the others:
//   has_range              The exchange of try_again reads the flag again.
//   keep, the load and the swap
//                          The two read the word of one neighbor, and one acquire of the two gives
//                          this thread the range.  The swap stores the empty word.
//   try_again, the loads   The exchange reads the place again, and the cursor only picks the first
//                          place of a walk.
//   try_again, the release The two exchanges store the empty word, which publishes nothing.
//   try_put_, the acquire  The place is empty, so the thread reads nothing behind it.
//   raise_flag_, the acquire
//                          An exchange carries the release of an earlier raise in each order.
//   count_lost, lost, count_waiting
//                          Counts for a report, which the join of a test orders.
//
// It is a question for a person and no permission.
constexpr ::fixy::TextView kQuestions{"has_range: load acquire: relaxed\n"
                                      "keep: load acquire: relaxed\n"
                                      "keep: cas acq_rel: acquire, release, relaxed\n"
                                      "keep: failed cas acquire: relaxed\n"
                                      "try_again: read-modify-write acq_rel: acquire\n"
                                      "try_again: load acquire: relaxed\n"
                                      "try_again: load acquire: relaxed\n"
                                      "try_again: read-modify-write acq_rel: acquire\n"
                                      "try_again: store release: relaxed\n"
                                      "count_lost: read-modify-write acq_rel: acquire, release, relaxed\n"
                                      "lost: load acquire: relaxed\n"
                                      "count_waiting: load acquire: relaxed\n"
                                      "try_put_: cas acq_rel: release\n"
                                      "try_put_: failed cas acquire: relaxed\n"
                                      "raise_flag_: read-modify-write acq_rel: release\n"};

}  // namespace

int main() {
    if (model::is_part_run("orders")) {
        expect_orders("RangeEnd.h", kQuestions, run_each_program);
        return 0;
    }
    if (model::is_part_run("four_threads")) {
        expect_success("two keeps beside two tries", run_two_keeps_beside_two_tries);
        return 0;
    }
    expect_success("a keep beside two tries", run_keep_beside_two_tries<false, Layout::with_gaps>);
    expect_success("a keep beside two tries, with a range that waits",
                   run_keep_beside_two_tries<true, Layout::with_gaps>);
    expect_success("a keep beside two tries, with a neighbor that waits",
                   run_keep_beside_two_tries<true, Layout::side_by_side>);
    expect_success("two keeps beside a try, with room for two of three",
                   run_two_keeps_beside_a_try<2, Layout::with_gaps>);
    expect_success("two keeps beside a try, side by side", run_two_keeps_beside_a_try<3, Layout::side_by_side>);
    expect_success("a join of both neighbors beside a try", run_join_of_both_neighbors);
    expect_success("a file and memory beside two tries", run_file_beside_memory);
    expect_failure("an unmap before the exchange", "a data race", run_unmap_before_the_exchange);
    expect_failure("the flag down after the walk", "a range waits and the flag of the table is down",
                   run_flag_after_the_walk);
    expect_failure("a flag that a store raises", "a range waits and the flag of the table is down",
                   run_flag_with_a_store);
    expect_failure("the frames after the word", "a data race", run_frames_after_the_word);
    expect_failure("a join that leaves the neighbor", "a range was unmapped two times",
                   run_join_that_leaves_the_neighbor);
    return 0;
}
