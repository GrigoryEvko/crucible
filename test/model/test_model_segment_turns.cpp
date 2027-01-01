// The turns of foundation/alloc/SegmentTurns.h give each segment to one thread at a time, and
// a take of the writer never waits for a different thread, in the executions of some small
// programs.  The search runs each execution of the programs with two threads and of the ones
// with a slow thread.  Of a writer, a reader and a keeper it runs the executions with at most
// one preemption, or two in a large run.
//
// A program is a buffer with one word for each row, and a turn has one row or two.  A writer
// waits for room, enters each turn at its first row, writes the row and publishes it.  A
// reader reads the rows, leaves each turn that it read to its end, and publishes the release.
// A keeper provides segments with pages and gives idle ones back.  Its fill writes nothing,
// because a populate changes no byte.  Its give-back writes the rows, because the kernel puts
// zeros into the pages.  The rows are plain memory, so a segment with two owners is a data
// race.  The table of the turns is plain memory too.  A place of it gets a second turn after
// 2 * live turns, so one program enters more turns than that.
//
// Two parts of the turns have no program here.  leave_unfilled runs only at a reset, with the two ends
// of the log on one thread.  prepare_enter changes no set and gives a hint.  The tells of the drain
// stage are in test_model_park_word.cpp.
//
// A take that finds no segment searches again.  In the programs of a slow thread, the keeper
// stays in its call of the kernel, and the reader stays behind its release, until the writer
// ends.  So a take that waits for one of them has no end, and the checker names it.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/alloc/SegmentTurns.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace alloc = ::foundation::alloc;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using model::is_large_run;
using model::is_part_run;

constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The rules that a wrong form of a program leaves out.
enum class Missing : std::uint8_t {
    nothing,
    // The reader leaves a turn after the read of its rows.
    read_before_leave,
    // The reader publishes a release after it left each turn of the release.
    leave_before_release,
    // The keeper owns the segment whose pages it gives back.
    owner_of_the_give_back,
    // The writer reads the release with an acquire.
    acquire_of_the_release,
};

// A buffer of Live live turns of Rows rows, with Late late segments.
template <std::size_t Live, std::size_t Rows, Missing Rule = Missing::nothing, std::size_t Late = 0>
class Buffer final {
public:
    static constexpr std::size_t kSegments = Live + 2 + Late;
    using Turns = alloc::SegmentTurns<kSegments>;
    using Segment = typename Turns::Segment;

    // The rows from zero up to last.  The counters hold the count of the published rows and of
    // the released ones.
    void write(std::uint32_t last) noexcept {
        for (std::uint32_t row = 0; row <= last; ++row) {
            while (row - read_release_() >= Live * Rows)
                CRUCIBLE_SPIN_PAUSE;
            if (row % Rows == 0) static_cast<void>(turns_.enter(row / Rows));
            rows_.set(place_of_(row), row + 1);
            published_.store_release(row + 1);
        }
    }

    // Reads the rows from first up to last, and releases them at one time.
    void read(model::Run run, std::uint32_t first, std::uint32_t last) noexcept {
        wait_for_row(last);
        for (std::uint32_t row = first; row <= last; ++row) {
            auto const place = place_of_(row);
            if constexpr (Rule == Missing::read_before_leave) leave_at_the_end_(row);
            run.require(rows_.at(place) == row + 1, "a reader finds a different row");
            if constexpr (Rule != Missing::read_before_leave) leave_at_the_end_(row);
        }
        released_.store_release(Releaser{}, last + 1);
    }

    // Publishes a release with no end of a turn, as only a wrong form does.
    void publish_release(std::uint32_t rows) noexcept
        requires(Rule == Missing::leave_before_release)
    {
        released_.store_release(Releaser{}, rows);
    }

    void wait_for_row(std::uint32_t row) const noexcept {
        while (published_.load_acquire() <= row)
            CRUCIBLE_SPIN_PAUSE;
    }

    // One step of the keeper up to a lead.
    void provide(std::size_t lead) noexcept {
        static_cast<void>(turns_.provide_one(lead, [](Segment /*segment*/) noexcept { return true; }));
    }

    // The same step with a call of the kernel that ends after the row last of the writer.
    void provide_until(std::size_t lead, std::uint32_t last) noexcept {
        static_cast<void>(turns_.provide_one(lead, [this, last](Segment /*segment*/) noexcept {
            wait_for_row(last);
            return true;
        }));
    }

    // One step of the keeper down to the ready segments that it keeps.
    void give_back(std::size_t keep) noexcept {
        if constexpr (Rule == Missing::owner_of_the_give_back) {
            // A look at the count, and then a write into a segment that the keeper does not own.
            if (turns_.ready_count() > keep) rows_.set(::fixy::index<0>(), 0);
        } else {
            static_cast<void>(turns_.give_back_one(keep, [this](Segment segment) noexcept { return clear_(segment); }));
        }
    }

    // The keeper empties each cold segment.
    void give_back_cold() noexcept {
        turns_.give_back_cold(0, kSegments, [this](Segment segment) noexcept { return clear_(segment); });
    }

    // The keeper empties the first Count segments in one call, when each one is free.
    template <std::size_t Count>
    void give_back_range() noexcept {
        static_cast<void>(turns_.give_back_range(0, Count, [this]() noexcept {
            for (std::size_t position = 0; position < Count; ++position)
                static_cast<void>(clear_(Segment::check(position).expect("a range lies in the buffer")));
            return true;
        }));
    }

    // The keeper gives back the highest ready segment, whose unit is the first Count segments, as
    // LogRows::give_back_step does.  When each segment of the unit is free, the whole unit goes back
    // in one call.  Else each cold one goes back, and then the highest one alone.
    template <std::size_t Count>
    void give_back_highest() noexcept {
        for (Segment const highest : turns_.highest_ready()) {
            if (highest.raw() >= Count) return;
            bool const is_whole_unit = turns_.give_back_range(0, Count, [this]() noexcept {
                for (std::size_t position = 0; position < Count; ++position)
                    static_cast<void>(clear_(Segment::check(position).expect("a unit lies in the buffer")));
                return true;
            });
            if (is_whole_unit) return;
            auto const give = [this](Segment segment) noexcept { return clear_(segment); };
            turns_.give_back_cold(0, Count, give);
            static_cast<void>(turns_.give_back(highest, give));
        }
    }

    // True when each segment is free: the turns from next on enter each one, one after the
    // other.
    [[nodiscard]] bool is_whole(std::uint32_t next) noexcept {
        ::fixy::FixedArray<bool, kSegments> seen{};
        for (std::uint32_t turn = next; turn < next + kSegments; ++turn)
            seen.set(turns_.enter(turn).segment, true);
        for (auto const segment : seen.indices()) {
            if (!seen.at(segment)) return false;
        }
        return true;
    }

private:
    using RowPlace = ::fixy::Index<kSegments * Rows>;

    // The proof of the one thread that publishes a release.  The reader of the program is it.
    struct ReleaseRole final {};
    using Releaser = ::foundation::SoleWriterProof<Buffer, ReleaseRole>;

    [[nodiscard]] static RowPlace place_at_(Segment segment, std::size_t offset) noexcept {
        return RowPlace::check(segment.raw() * Rows + offset).expect("a row lies in its segment");
    }
    [[nodiscard]] RowPlace place_of_(std::uint32_t row) const noexcept {
        return place_at_(turns_.segment_of(row / Rows), row % Rows);
    }
    // Writes the rows of a segment that the keeper owns, as the kernel does when the pages go back.
    [[nodiscard]] bool clear_(Segment segment) noexcept {
        for (std::size_t offset = 0; offset < Rows; ++offset)
            rows_.set(place_at_(segment, offset), 0);
        return true;
    }
    // The release as the writer reads it.  The wrong form takes the read of the releaser, which
    // has no order, because the releaser reads its own stores.
    [[nodiscard]] std::uint32_t read_release_() const noexcept {
        if constexpr (Rule == Missing::acquire_of_the_release)
            return released_.load_owned(Releaser{});
        else
            return released_.load_acquire();
    }
    void leave_at_the_end_(std::uint32_t row) noexcept {
        if (row % Rows == Rows - 1) turns_.leave(row / Rows);
    }

    Turns turns_{kAlloc,
                 ::foundation::core::mint_power_of_two<alloc::LiveTurnsTag>(std::uint64_t{Live})
                     .expect("the count of the live turns is a power of two"),
                 Late};
    ::fixy::FixedArray<std::uint32_t, kSegments * Rows> rows_{};
    ::foundation::core::Atomic<std::uint32_t> published_{0};
    ::foundation::core::Atomic<std::uint32_t, Releaser> released_{0};
};

// A writer, a reader of each row alone, and a keeper that gives one segment back, provides one
// and gives one back again.
template <std::size_t Live, std::size_t Rows, std::uint32_t Last, Missing Rule = Missing::nothing>
void run_turns(model::Run run) noexcept {
    Buffer<Live, Rows, Rule> buffer{};
    run.threads([&]() noexcept { buffer.write(Last); },
                [&]() noexcept {
                    for (std::uint32_t row = 0; row <= Last; ++row)
                        buffer.read(run, row, row);
                },
                [&]() noexcept {
                    buffer.give_back(0);
                    buffer.provide(1);
                    buffer.give_back(0);
                });
    run.require(buffer.is_whole((Last + 1) / Rows), "a segment is lost");
}

// The keeper moves each free segment from the one set to the other while the writer takes its
// first one.  So a search that reads each set one time can find nothing.
template <std::size_t Live>
void run_moves_beside_a_take(model::Run run) noexcept {
    Buffer<Live, 1> buffer{};
    run.threads([&]() noexcept { buffer.write(0); },
                [&]() noexcept {
                    for (std::size_t lead = 1; lead <= Live + 2; ++lead)
                        buffer.provide(lead);
                });
}

// A keeper that empties each cold segment while the writer takes one of them.
template <std::size_t Live, std::uint32_t Last>
void run_cold_give_back(model::Run run) noexcept {
    Buffer<Live, 1> buffer{};
    run.threads([&]() noexcept { buffer.write(Last); },
                [&]() noexcept {
                    for (std::uint32_t row = 0; row <= Last; ++row)
                        buffer.read(run, row, row);
                },
                [&]() noexcept { buffer.give_back_cold(); });
    run.require(buffer.is_whole(Last + 1), "a segment is lost");
}

// A writer that takes a late segment while the keeper provides the other ones, and a keeper that
// empties a range of two segments in one call.  The buffer has two late segments, so segments stay
// free while the keeper holds the range.
template <std::uint32_t Last>
void run_late_and_range(model::Run run) noexcept {
    Buffer<1, 1, Missing::nothing, 2> buffer{};
    run.threads([&]() noexcept { buffer.write(Last); },
                [&]() noexcept {
                    for (std::uint32_t row = 0; row <= Last; ++row)
                        buffer.read(run, row, row);
                },
                [&]() noexcept {
                    buffer.provide(2);
                    buffer.template give_back_range<2>();
                });
    run.require(buffer.is_whole(Last + 1), "a segment is lost");
}

// A keeper that provides two segments and gives the highest one back with its unit, beside a writer
// that can hold a segment of the unit.
template <std::uint32_t Last>
void run_unit_give_back(model::Run run) noexcept {
    Buffer<1, 1, Missing::nothing, 2> buffer{};
    run.threads([&]() noexcept { buffer.write(Last); },
                [&]() noexcept {
                    for (std::uint32_t row = 0; row <= Last; ++row)
                        buffer.read(run, row, row);
                },
                [&]() noexcept {
                    buffer.provide(2);
                    buffer.template give_back_highest<2>();
                });
    run.require(buffer.is_whole(Last + 1), "a segment is lost");
}

// The keeper is the reader, as the publish stage of the background thread is: it provides and
// gives back between its releases.
template <std::size_t Live, std::uint32_t Last>
void run_reader_that_keeps(model::Run run) noexcept {
    Buffer<Live, 1> buffer{};
    run.threads([&]() noexcept { buffer.write(Last); },
                [&]() noexcept {
                    buffer.provide(2);
                    for (std::uint32_t row = 0; row <= Last; ++row)
                        buffer.read(run, row, row);
                    buffer.give_back(1);
                    buffer.provide(2);
                    buffer.give_back(0);
                });
    run.require(buffer.is_whole(Last + 1), "a segment is lost");
}

// Keepers that hold one segment each until the writer ends.  The turns have two rows, so the
// turn before the one that the writer enters is live.  With one keeper, one segment is free.
template <std::size_t Keepers>
void run_slow_keepers(model::Run run) noexcept {
    constexpr std::uint32_t kLast = 2;
    Buffer<1, 2> buffer{};
    if constexpr (Keepers == 1)
        run.threads([&]() noexcept { buffer.write(kLast); }, [&]() noexcept { buffer.read(run, 0, 0); },
                    [&]() noexcept { buffer.provide_until(3, kLast); });
    else
        run.threads([&]() noexcept { buffer.write(kLast); }, [&]() noexcept { buffer.read(run, 0, 0); },
                    [&]() noexcept { buffer.provide_until(3, kLast); },
                    [&]() noexcept { buffer.provide_until(3, kLast); });
}

// A reader that releases two turns at one time and then stays away until the writer ends, and
// a keeper that holds one segment until then.
template <Missing Rule = Missing::nothing>
void run_slow_reader(model::Run run) noexcept {
    constexpr std::uint32_t kLast = 3;
    Buffer<2, 1, Rule> buffer{};
    run.threads([&]() noexcept { buffer.write(kLast); },
                [&]() noexcept {
                    if constexpr (Rule == Missing::leave_before_release) {
                        buffer.wait_for_row(1);
                        buffer.publish_release(2);
                        buffer.wait_for_row(kLast);
                    } else {
                        buffer.read(run, 0, 1);
                        buffer.wait_for_row(kLast);
                    }
                },
                [&]() noexcept { buffer.provide_until(4, kLast); });
}

// The orders of AtomicBitSet.h that the turns do not need.  A put of a segment is only a
// release, and a take only an acquire.  Each look before a take can be relaxed, because the
// take decides.  Other users of the set need its stronger orders.
constexpr ::fixy::TextView kQuestions{"or_word_: read-modify-write acq_rel: release\n"
                                      "and_word_: read-modify-write acq_rel: acquire\n"
                                      "test: load acquire: relaxed\n"
                                      "take_first_in: load acquire: relaxed\n"
                                      "count_before: load acquire: relaxed\n"};

constexpr model::Limits kOnePreemption{.preemptions = 1};
constexpr model::Limits kTwoPreemptions{.executions = 100000000, .preemptions = 2};

}  // namespace

int main() {
    // The one long search runs in parts.
    if (is_part_run("two_rows")) {
        expect_success("one live turn of two rows", run_turns<1, 2, 3>,
                       {.preemptions = 1, .part = model::search_part_of_run()});
        return 0;
    }
    expect_success("one live turn of one row", run_turns<1, 1, 1>, kOnePreemption);
    expect_success("a second turn in a place of the table", run_turns<1, 1, 2>, kOnePreemption);
    expect_success("a take beside a keeper that moves each free segment", run_moves_beside_a_take<1>);
    expect_success("a keeper that empties the cold segments", run_cold_give_back<1, 1>, kOnePreemption);
    expect_success("a late segment and a give-back of a range", run_late_and_range<1>, kOnePreemption);
    expect_success("a give-back of the highest segment with its unit", run_unit_give_back<1>, kOnePreemption);
    expect_success("a reader that keeps the segments", run_reader_that_keeps<1, 1>);
    expect_success("a keeper that stays in the kernel", run_slow_keepers<1>);
    expect_success("a reader that stays behind its release", run_slow_reader<>);
    expect_failure("a turn that ends before the read of its row", "a data race",
                   run_turns<1, 1, 1, Missing::read_before_leave>, kOnePreemption);
    expect_failure("a give-back of a segment that the keeper does not own", "a data race",
                   run_turns<1, 1, 1, Missing::owner_of_the_give_back>, kOnePreemption);
    expect_failure("a read of the release with no acquire", "a data race",
                   run_turns<1, 1, 2, Missing::acquire_of_the_release>, kOnePreemption);
    expect_failure("two keepers", "a spin waits for a store that no thread does", run_slow_keepers<2>);
    expect_failure("a release before the end of its turns", "a spin waits for a store that no thread does",
                   run_slow_reader<Missing::leave_before_release>);
    expect_orders("AtomicBitSet.h", kQuestions, run_turns<1, 1, 1>, kOnePreemption);
    if (!is_large_run()) return 0;

    expect_success("two live turns", run_turns<2, 1, 2>, kTwoPreemptions);
    expect_success("one live turn of two rows, two preemptions", run_turns<1, 2, 3>, kTwoPreemptions);
    expect_success("a late segment and a give-back of a range, two preemptions", run_late_and_range<2>,
                   kTwoPreemptions);
    expect_success("a reader that keeps the segments of two live turns", run_reader_that_keeps<2, 2>, kTwoPreemptions);
    return 0;
}
