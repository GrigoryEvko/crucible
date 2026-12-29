// Each range of the table of foundation/os/RangeEnd.h is unmapped at most one time, and no
// range is forgotten in silence, in each execution of some small programs.
//
// A range here is two plain words: the count of its tries and the count of its unmaps.  Only the
// thread with the range in its hand writes them.  So two threads that have one range at one time
// are a data race.  The kernel of a program refuses the first try of a range, and it takes a
// later one.
//
// The threads of a program keep a range or try the ranges again, as the ends of some owners do
// side by side.  After the threads, each range is unmapped, or it is in the table, or the table
// counts it as lost.  When a range is in the table, the flag of the table is up, so a later end
// finds it.  Some later tries then empty the table.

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

// The word of the range of a number: one page, whose address is the number from one on.
[[nodiscard]] WaitingRange word_of(std::uint32_t raw) noexcept {
    return WaitingRange::of(std::uint64_t{raw + 1} * os::kWaitingPageBytes, os::kWaitingPageBytes);
}
[[nodiscard]] std::uint32_t number_of(WaitingRange range) noexcept {
    return ::fixy::narrow<std::uint32_t>(range.first() / os::kWaitingPageBytes - 1).expect("a program has few ranges");
}

// A table of a program with its ranges.
template <std::size_t Places, std::size_t FilePlaces>
struct Process final {
    os::RangeTable<Places, FilePlaces> table{};
    ::fixy::FixedArray<std::uint32_t, kRanges> tries{};
    ::fixy::FixedArray<std::uint32_t, kRanges> unmaps{};

    // The unmap of the kernel, which refuses the first try of each range.
    [[nodiscard]] bool unmap(std::uint32_t raw) noexcept {
        RangeIndex const range = index_of(raw);
        std::uint32_t const before = tries.at(range);
        tries.set(range, before + 1);
        if (before == 0) return false;
        unmaps.set(range, unmaps.at(range) + 1);
        return true;
    }

    // The end of an owner whose unmap the kernel refused, and the end of one whose unmap worked.
    void keep(std::uint32_t raw, RangeBacking backing) noexcept { table.keep(word_of(raw), backing); }
    void try_again() noexcept {
        if (!table.has_range()) return;
        table.try_again([this](WaitingRange range) noexcept { return unmap(number_of(range)); });
    }

    [[nodiscard]] std::uint32_t count_unmaps() const noexcept {
        std::uint32_t count = 0;
        for (RangeIndex const range : ::fixy::IndexRange<kRanges>{})
            count += unmaps.at(range);
        return count;
    }

    // What holds after the threads of a program with a count of ranges, and after the later ends.
    void check(model::Run run, std::uint32_t ranges) noexcept {
        for (RangeIndex const range : ::fixy::IndexRange<kRanges>{})
            run.require(unmaps.at(range) <= 1, "a range was unmapped two times");
        std::uint32_t const waiting = table.count_waiting();
        run.require(count_unmaps() + waiting + table.lost() == ranges, "a range is nowhere");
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
template <bool OneWaits>
void run_keep_beside_two_tries(model::Run run) noexcept {
    Process<2, 0> process{};
    if constexpr (OneWaits) process.keep(1, RangeBacking::memory);
    run.threads([&]() noexcept { process.keep(0, RangeBacking::memory); }, [&]() noexcept { process.try_again(); },
                [&]() noexcept { process.try_again(); });
    process.check(run, OneWaits ? 2 : 1);
}

// Two ends that keep a range, beside one that tries the ranges, with a range in the table.  The table
// has room for two of the three, so one of them can be lost.
void run_two_keeps_beside_a_try(model::Run run) noexcept {
    Process<2, 0> process{};
    process.keep(2, RangeBacking::memory);
    run.threads([&]() noexcept { process.keep(0, RangeBacking::memory); },
                [&]() noexcept { process.keep(1, RangeBacking::memory); }, [&]() noexcept { process.try_again(); });
    process.check(run, 3);
}

// A range of a file and one of memory, each with a place of its own, beside two ends that try them.
void run_file_beside_memory(model::Run run) noexcept {
    Process<2, 1> process{};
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

void run_each_program(model::Run run) noexcept {
    switch (run.pick(4)) {
        case 0:
            return run_keep_beside_two_tries<false>(run);
        case 1:
            return run_keep_beside_two_tries<true>(run);
        case 2:
            return run_two_keeps_beside_a_try(run);
        default:
            return run_file_beside_memory(run);
    }
}

// The orders of RangeEnd.h that no program here needs.  The ones that the table needs are the
// release of the swap that keeps a range and the acquire of the exchange that takes it, which give
// the range from one thread to the next, and the release of a raise of the flag with the acquire of
// the exchange that takes the flag down.  The reasons for the others:
//   has_range              The exchange of try_again reads the flag again.
//   keep, the load         The swap reads the place again.
//   keep, the acquire      The place is empty, so the thread reads nothing behind it.
//   try_again, the load    The exchange reads the place again.
//   try_again, the release The two exchanges store the empty word, which publishes nothing.
//   try_again, the cursor  It only picks the first place of a walk.
//   raise_flag_, the acquire
//                          An exchange carries the release of an earlier raise in each order.
//   count_lost, lost, count_waiting
//                          Counts for a report, which the join of a test orders.
//
// It is a question for a person and no permission.
constexpr ::fixy::TextView kQuestions{"has_range: load acquire: relaxed\n"
                                      "keep: load acquire: relaxed\n"
                                      "keep: cas acq_rel: release\n"
                                      "keep: failed cas acquire: relaxed\n"
                                      "try_again: read-modify-write acq_rel: acquire\n"
                                      "try_again: load acquire: relaxed\n"
                                      "try_again: load acquire: relaxed\n"
                                      "try_again: read-modify-write acq_rel: acquire\n"
                                      "try_again: store release: relaxed\n"
                                      "count_lost: read-modify-write acq_rel: acquire, release, relaxed\n"
                                      "lost: load acquire: relaxed\n"
                                      "count_waiting: load acquire: relaxed\n"
                                      "raise_flag_: read-modify-write acq_rel: release\n"};

}  // namespace

int main() {
    expect_success("a keep beside two tries", run_keep_beside_two_tries<false>);
    expect_success("a keep beside two tries, with a range that waits", run_keep_beside_two_tries<true>);
    expect_success("two keeps beside a try, with room for two of three", run_two_keeps_beside_a_try);
    expect_success("a file and memory beside two tries", run_file_beside_memory);
    expect_failure("an unmap before the exchange", "a data race", run_unmap_before_the_exchange);
    expect_failure("the flag down after the walk", "a range waits and the flag of the table is down",
                   run_flag_after_the_walk);
    expect_failure("a flag that a store raises", "a range waits and the flag of the table is down",
                   run_flag_with_a_store);
    expect_orders("RangeEnd.h", kQuestions, run_each_program);
    return 0;
}
