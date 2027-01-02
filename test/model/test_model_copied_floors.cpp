// No thread writes over a record that the build stage still reads (crucible/CopiedFloors.h), in each
// execution of some small programs.
//
// Three threads stand for the pipeline.  The copier reads the records of a work and then stores the
// floor.  The releaser loads the floor and then moves the tail.  The producer loads the tail and then
// writes the next lap over each record before it.  A record is a plain word, so a write that no order
// puts after its read is a race, and the checker refuses it.

#include "Litmus.h"
#include "Runtime.h"

#include <crucible/CopiedFloors.h>
#include <fixy/Core.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;

// The proof of the copier, and the two positions of a log.
struct Copier final {};
struct RecordPosition final {
    std::uint64_t value = 0;
};
struct TailPosition final {
    std::uint64_t value = 0;
};
using Floors = crucible::CopiedFloors<Copier, RecordPosition, TailPosition>;

constexpr std::uint64_t kRecords = 2;

// The log of the programs: a record and a tail for each position, and the two release positions.
struct Log final {
    ::fixy::FixedArray<std::uint32_t, kRecords> records{};
    ::fixy::FixedArray<std::uint32_t, kRecords> tails{};
    ::fixy::Atomic<std::uint64_t> released_records{0u};
    ::fixy::Atomic<std::uint64_t> released_tails{0u};
};

[[nodiscard]] ::fixy::Index<kRecords> place_of(std::uint64_t position) noexcept {
    return ::fixy::Index<kRecords>::check(position).expect("a position of the log");
}

// Copies the work at one position: its record and its tail are of the first lap.
void copy_work(model::Run run, Log const& log, std::uint64_t position) noexcept {
    run.require(log.records.at(place_of(position)) == 0, "a copy has a record of the next lap");
    run.require(log.tails.at(place_of(position)) == 0, "a copy has a tail of the next lap");
}

// One turn of the publish stage.
void release(Log& log, Floors const& floors) noexcept {
    log.released_records.store_release(floors.records().value);
    log.released_tails.store_release(floors.tails().value);
}

// The producer writes the next lap over each record and each tail that it got back.
void write_next_lap(Log& log) noexcept {
    std::uint64_t const records = log.released_records.load_acquire();
    for (std::uint64_t position = 0; position < records; ++position)
        log.records.set(place_of(position), 1);
    std::uint64_t const tails = log.released_tails.load_acquire();
    for (std::uint64_t position = 0; position < tails; ++position)
        log.tails.set(place_of(position), 1);
}

// The copier copies two works, and the message behind each work brings its floor.  Early true stores
// the floor of a work before its copy, which the rule of the header forbids.
template <bool Early>
void run_two_works(model::Run run) noexcept {
    Log log{};
    Floors floors{RecordPosition{}, TailPosition{}};
    run.threads(
        [&]() noexcept {
            for (std::uint64_t position = 0; position < kRecords; ++position) {
                if constexpr (Early) floors.store(Copier{}, {position + 1}, {position + 1});
                copy_work(run, log, position);
                if constexpr (!Early) floors.store(Copier{}, {position + 1}, {position + 1});
            }
        },
        [&]() noexcept { release(log, floors); }, [&]() noexcept { write_next_lap(log); });
}

// The releaser takes two turns while the copier goes on, and its floors only grow.
void run_two_turns(model::Run run) noexcept {
    Log log{};
    Floors floors{RecordPosition{}, TailPosition{}};
    run.threads(
        [&]() noexcept {
            copy_work(run, log, 0);
            floors.store(Copier{}, {1}, {1});
            copy_work(run, log, 1);
            floors.store(Copier{}, {2}, {2});
        },
        [&]() noexcept {
            std::uint64_t const first = floors.records().value;
            release(log, floors);
            run.require(floors.records().value >= first, "a floor went back");
            write_next_lap(log);
        });
}

// The copier copies one work of two records.  It stores the floor of the records after the first one,
// and both floors after the last one.  Early true stores that first floor before its copy.
template <bool Early>
void run_parts_of_one_work(model::Run run) noexcept {
    Log log{};
    Floors floors{RecordPosition{}, TailPosition{}};
    run.threads(
        [&]() noexcept {
            if constexpr (Early) floors.store_records(Copier{}, {1});
            copy_work(run, log, 0);
            if constexpr (!Early) floors.store_records(Copier{}, {1});
            copy_work(run, log, 1);
            floors.store(Copier{}, {2}, {2});
        },
        [&]() noexcept { release(log, floors); }, [&]() noexcept { write_next_lap(log); });
}

void run_each_program(model::Run run) noexcept {
    std::uint32_t const program = run.pick(3);
    if (program == 0) return run_two_works<false>(run);
    if (program == 1) return run_parts_of_one_work<false>(run);
    run_two_turns(run);
}

// Each order of the header is necessary.
constexpr ::fixy::TextView kQuestions{""};

}  // namespace

int main() {
    expect_success("two works", run_two_works<false>);
    expect_success("two turns", run_two_turns);
    expect_success("parts of one work", run_parts_of_one_work<false>);
    expect_failure("a floor before its copy", "a data race", run_two_works<true>);
    expect_failure("a floor of a part before its copy", "a data race", run_parts_of_one_work<true>);
    expect_orders("CopiedFloors.h", kQuestions, run_each_program);
    return 0;
}
