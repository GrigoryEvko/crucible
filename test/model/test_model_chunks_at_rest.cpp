// No chunk has two users at one time, no page goes back under a user, and no chunk gets lost, in
// each execution of some small programs of takes, releases and passes of the purge.
//
// The programs call the functions of the chunks at rest of foundation/alloc/Purge.h.  A chunk
// here is an entry, a state word, a plain word that stands for its pages, and the plain fields
// that a refusal writes.  Each user writes the pages, and a decommit clears them.  So a user
// beside a decommit is a data race, and so is a user that does not see the writes of the last
// one.  An edge of the state word from a wrong state is a failure, as it ends the process in the
// product (foundation/alloc/RecordLease.h).
//
// The stack is one word with a bit for each chunk, because the stacks of
// foundation/alloc/Orphans.h need a table in mapped memory.  Its push and its pop have the orders
// of NodeStacks.  The passes copy the steps of ChunkSource::purge_step_ of
// src/foundation/alloc/Window.cpp, and the search picks whether the kernel takes or refuses each
// decommit.  A child of a fork is a program that begins with the words that the step of a
// different process left.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/alloc/Purge.h>
#include <foundation/core/Atomic.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
using alloc::ChunkOwner;
using alloc::RestKind;
using alloc::RestWords;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using model::is_large_run;

// The rule that a program leaves out.
enum class Missing : std::uint8_t {
    none,
    // A take asks if the epoch changed.
    look_at_epoch,
    // A take compares the whole epoch and not only its parity.
    whole_epoch,
    // A take reads the epoch before its first read of the entry.
    epoch_first,
    // A take asks if a step runs.
    look_at_step,
    // A take asks whose step runs.
    look_at_process,
    // A release stores the entry after the edge of the record.
    edge_before_entry,
    // The end of a refused purge stores the entry after the fields.
    fields_before_entry,
    // A take pushes the chunk back that a step has.
    push_back,
};

// The states of a record.
enum class State : std::uint32_t {
    owned,
    dirty,
    purged,
};

// The process of the program, and the one that a fork left.
constexpr std::uint64_t kProcess = 7;
constexpr std::uint64_t kParent = 6;
constexpr ChunkOwner kHeap = alloc::owner_entry_of(alloc::HeapId{1});

struct ChunkCells final {
    core::Atomic<ChunkOwner> entry{kHeap};
    core::Atomic<State> state{State::owned};
    // The pages, which the user of the chunk writes and a decommit clears.
    std::uint32_t pages = 0;
    std::uint32_t stamp = 0;
    std::uint32_t refusals = 0;
};

// The record of one chunk of a program, for the functions of Purge.h.
class ModelChunk final {
public:
    ModelChunk(model::Run run, ChunkCells& cells) noexcept : run_{run}, cells_{cells} {}

    [[nodiscard]] bool is_dirty() const noexcept { return cells_.state.load_acquire() == State::dirty; }
    [[nodiscard]] bool is_purged() const noexcept { return cells_.state.load_acquire() == State::purged; }
    void become_dirty(std::uint32_t epoch) const noexcept {
        cells_.stamp = epoch;
        take_edge(State::owned, State::dirty);
    }
    void become_purged() const noexcept {
        cells_.refusals = 0;
        take_edge(State::dirty, State::purged);
    }
    void note_refusal(std::uint32_t epoch) const noexcept {
        cells_.stamp = epoch;
        cells_.refusals += 1;
    }
    // The first refusal waits one flip, and the second one waits two (backoff_flips of
    // foundation/alloc/Metadata.h).
    [[nodiscard]] bool is_backing_off(std::uint32_t epoch) const noexcept {
        return epoch - cells_.stamp < cells_.refusals;
    }
    void take_edge(State from, State to) const noexcept {
        run_.require(cells_.state.cas_acq_rel(from, to).is_ok(), "an edge of a record begins in a wrong state");
    }
    void clear_refusals() const noexcept { cells_.refusals = 0; }

private:
    model::Run run_;
    ChunkCells& cells_;
};

template <Missing Rule, std::uint32_t kChunks>
    requires(kChunks == 1 || kChunks == 2)
class Source final {
public:
    explicit Source(model::Run run) noexcept : run_{run} {}

    // A user that has the chunk writes its pages, and nobody else writes them in that time.
    void use(std::uint32_t index) noexcept {
        cells_(index).pages = 1;
        cells_(index).pages += 1;
        run_.require(cells_(index).pages == 2, "the pages of a user go back");
    }

    void release(std::uint32_t index) noexcept {
        std::uint32_t const epoch = words_.epoch();
        if constexpr (Rule == Missing::edge_before_entry) {
            cells_(index).entry.store_release(alloc::dirty_entry_of(epoch));
            chunk_(index).become_dirty(epoch);
        } else {
            alloc::rest_chunk(cells_(index).entry, chunk_(index), epoch);
        }
        push_(index);
    }

    // The take of take_dirty_chunk: it passes over the chunks of a step, and it puts them back.
    // It gives the index of its chunk, or kChunks.
    [[nodiscard]] std::uint32_t take() noexcept {
        std::uint32_t passed = 0;
        std::uint32_t taken = kChunks;
        while (taken == kChunks) {
            std::uint32_t const index = pop_();
            if (index == kChunks) break;
            ::fixy::Option<RestKind> const kind = try_take_(index);
            if (kind.is_none()) {
                passed |= std::uint32_t{1} << index;
            } else {
                begin_life_(index, kind == ::fixy::some(RestKind::purged));
                taken = index;
            }
        }
        for (std::uint32_t index = 0; index < kChunks; ++index)
            if ((passed & (std::uint32_t{1} << index)) != 0 && Rule != Missing::push_back) push_(index);
        return taken;
    }

    // True when the take got a chunk.
    bool take_and_use() noexcept {
        std::uint32_t const index = take();
        if (index != kChunks) use(index);
        return index != kChunks;
    }

    // The passes of the purger.  The search picks if the flip is in the step that has the chunks, or
    // in a further step of the pass.  The order of the calls of Purge.h is also in purge_step_ and
    // purge_batch_ of src/foundation/alloc/Window.cpp, so a change of one of the two changes the other.
    void run_passes(std::uint32_t passes) noexcept {
        bool const has_further_step = run_.pick(2) == 1;
        for (std::uint32_t pass = 0; pass < passes; ++pass) {
            begin_step_();
            purge_each_(words_.epoch());
            if (has_further_step) {
                words_.end_step();
                begin_step_();
            }
            words_.flip();
            words_.end_step();
        }
    }

    // A fork stopped the step of the parent, which had the chunk.
    void leave_in_a_step_of_the_parent(std::uint32_t index) noexcept {
        run_.require(words_.try_begin_step(kParent), "no step runs at the start");
        cells_(index).entry.store_release(ChunkOwner::none);
    }

    // Nobody runs now, so each chunk is with a user or on the stack.
    void require_one_place() noexcept {
        for (std::uint32_t index = 0; index < kChunks; ++index) {
            bool const is_on_stack = (stack_.load_acquire() & (std::uint32_t{1} << index)) != 0;
            bool const is_owned = cells_(index).state.load_acquire() == State::owned;
            run_.require(is_on_stack != is_owned, "a chunk is lost, or it has two places");
        }
    }

private:
    [[nodiscard]] ChunkCells& cells_(std::uint32_t index) noexcept { return index == 0 ? first_ : second_; }
    [[nodiscard]] ModelChunk chunk_(std::uint32_t index) noexcept { return ModelChunk{run_, cells_(index)}; }

    void push_(std::uint32_t index) noexcept { static_cast<void>(stack_.fetch_or_acq_rel(std::uint32_t{1} << index)); }
    // The chunk with the higher index is above the other one.
    [[nodiscard]] std::uint32_t pop_() noexcept {
        for (std::uint32_t seen = stack_.load_acquire(); seen != 0; seen = stack_.load_acquire()) {
            std::uint32_t const index = (seen & 2U) != 0 ? 1 : 0;
            if (stack_.cas_acq_rel(seen, seen & ~(std::uint32_t{1} << index)).is_ok()) return index;
        }
        return kChunks;
    }

    // try_take_rest, or a form of it that leaves one rule out.
    [[nodiscard]] ::fixy::Option<RestKind> try_take_(std::uint32_t index) noexcept {
        if constexpr (Rule != Missing::look_at_epoch && Rule != Missing::whole_epoch && Rule != Missing::epoch_first
                      && Rule != Missing::look_at_step && Rule != Missing::look_at_process) {
            return alloc::try_take_rest(cells_(index).entry, chunk_(index), words_, kProcess);
        }
        ModelChunk const chunk = chunk_(index);
        core::Atomic<ChunkOwner>& entry = cells_(index).entry;
        for (;;) {
            std::uint32_t epoch = words_.epoch();
            ChunkOwner const seen = entry.load_acquire();
            if (seen != ChunkOwner::none) {
                if (entry.cas_acq_rel(seen, ChunkOwner::none).is_ok()) return ::fixy::some(RestKind::dirty);
                continue;
            }
            if (Rule == Missing::epoch_first) epoch = words_.epoch();
            if (chunk.is_purged()) return ::fixy::some(RestKind::purged);
            if (Rule == Missing::look_at_process && (words_.has_step_of(kProcess) || words_.has_step_of(kParent))) {
                return ::fixy::none;
            }
            if (Rule != Missing::look_at_step && words_.has_step_of(kProcess)) return ::fixy::none;
            if (entry.load_acquire() != ChunkOwner::none || !chunk.is_dirty()) continue;
            std::uint32_t const compared = Rule == Missing::whole_epoch ? 1 : ~std::uint32_t{0};
            if (Rule == Missing::look_at_epoch || ((words_.epoch() ^ epoch) & compared) == 0) {
                return ::fixy::some(RestKind::dirty);
            }
        }
    }

    // restart_chunk_: the two edges of the record, its fields, and then the entry.
    void begin_life_(std::uint32_t index, bool is_purged) noexcept {
        ModelChunk const chunk = chunk_(index);
        chunk.take_edge(is_purged ? State::purged : State::dirty, State::owned);
        chunk.clear_refusals();
        run_.require(!is_purged || cells_(index).pages == 0, "a purged chunk holds old bytes");
        cells_(index).entry.store_release(kHeap);
    }

    void begin_step_() noexcept { run_.require(words_.try_begin_step(kProcess), "two steps of one process run"); }

    // One step has all its chunks before the first decommit, and it ends the first one after the last
    // decommit.
    void purge_each_(std::uint32_t epoch) noexcept {
        std::uint32_t started = 0;
        for (std::uint32_t index = 0; index < kChunks; ++index)
            if (alloc::try_start_purge(cells_(index).entry, chunk_(index), epoch) == alloc::PurgeStart::started)
                started |= std::uint32_t{1} << index;
        std::uint32_t returned = 0;
        for (std::uint32_t index = 0; index < kChunks; ++index)
            if ((started & (std::uint32_t{1} << index)) != 0 && run_.pick(2) == 0) {
                cells_(index).pages = 0;
                returned |= std::uint32_t{1} << index;
            }
        for (std::uint32_t index = 0; index < kChunks; ++index)
            if ((started & (std::uint32_t{1} << index)) != 0)
                end_one_(index, epoch, (returned & (std::uint32_t{1} << index)) != 0);
    }

    void end_one_(std::uint32_t index, std::uint32_t epoch, bool is_returned) noexcept {
        ModelChunk const chunk = chunk_(index);
        if constexpr (Rule == Missing::fields_before_entry) {
            if (!is_returned) {
                cells_(index).entry.store_release(alloc::dirty_entry_of(epoch));
                return chunk.note_refusal(epoch);
            }
        }
        alloc::end_purge(cells_(index).entry, chunk, epoch, is_returned);
    }

    model::Run run_;
    ChunkCells first_{};
    ChunkCells second_{};
    core::Atomic<std::uint32_t> stack_{0};
    RestWords words_{};
};

// Each chunk of the source is on the stack, and it is aged.
template <class AnySource>
void rest_each(AnySource& source, std::uint32_t chunks) noexcept {
    for (std::uint32_t index = 0; index < chunks; ++index) {
        source.use(index);
        source.release(index);
    }
    source.run_passes(1);
}

// A take beside the passes of the purge.  A pass can refuse the aged chunk, so the next one can
// have it again.
template <Missing Rule, std::uint32_t Passes>
void run_take(model::Run run) noexcept {
    Source<Rule, 1> source{run};
    rest_each(source, 1);
    run.threads([&]() noexcept { source.take_and_use(); }, [&]() noexcept { source.run_passes(Passes); });
    source.require_one_place();
}

// A user releases its chunk and takes a chunk again, beside the passes of the purge.
template <Missing Rule, std::uint32_t Passes>
void run_release(model::Run run) noexcept {
    Source<Rule, 1> source{run};
    run.threads(
        [&]() noexcept {
            source.use(0);
            source.release(0);
            source.take_and_use();
        },
        [&]() noexcept { source.run_passes(Passes); });
    source.require_one_place();
}

// Two takes of one chunk beside the passes of the purge.
template <std::uint32_t Passes>
void run_two_takes(model::Run run) noexcept {
    Source<Missing::none, 1> source{run};
    rest_each(source, 1);
    run.threads([&]() noexcept { source.take_and_use(); }, [&]() noexcept { source.take_and_use(); },
                [&]() noexcept { source.run_passes(Passes); });
    source.require_one_place();
}

// A take with a second chunk below the first one, beside a pass that has both of them.
template <Missing Rule>
void run_pass_over(model::Run run) noexcept {
    Source<Rule, 2> source{run};
    rest_each(source, 2);
    run.threads([&]() noexcept { source.take_and_use(); }, [&]() noexcept { source.run_passes(1); });
    source.require_one_place();
}

// A child of a fork whose parent had the chunk in a step.  A take of the child gets the chunk at
// the latest when no step of the child runs.
template <Missing Rule, std::uint32_t Passes>
void run_child(model::Run run) noexcept {
    Source<Rule, 1> source{run};
    rest_each(source, 1);
    source.leave_in_a_step_of_the_parent(0);
    bool has_taken = false;
    if constexpr (Passes == 0) {
        has_taken = source.take_and_use();
    } else {
        run.threads([&]() noexcept { has_taken = source.take_and_use(); },
                    [&]() noexcept { source.run_passes(Passes); });
    }
    source.require_one_place();
    if (!has_taken) has_taken = source.take_and_use();
    run.require(has_taken, "a child never gets the chunk of a step of its parent");
}

constexpr Missing kWhole = Missing::none;

void run_each_program(model::Run run) noexcept {
    switch (run.pick(3)) {
        case 0:
            return run_take<kWhole, 2>(run);
        case 1:
            return run_release<kWhole, 2>(run);
        default:
            return run_child<kWhole, 1>(run);
    }
}

// The orders of Purge.h that these programs do not need, each with its reason:
//
//   try_begin_step        The swap of the first chunk of the step publishes the word.  A take that
//                         reads the word of a step leaves the chunk alone.
//   flip, the acquire     One purger writes the epoch, and it reads nothing through it.
//   try_take_rest,        The winner publishes nothing.  A purge that reads none leaves the chunk
//   the release           alone.
//   try_start_purge,      The load and the swap read the same entry, and one acquire of the two is
//   the acquire           enough.
//   a failed swap         The take reads the entry again, and the purge leaves the chunk alone.
//
// It is a question for a person and no permission.
constexpr ::fixy::TextView kQuestions{"try_begin_step: read-modify-write acq_rel: acquire, release, relaxed\n"
                                      "flip: read-modify-write acq_rel: release\n"
                                      "try_take_rest: cas acq_rel: acquire\n"
                                      "try_take_rest: failed cas acquire: relaxed\n"
                                      "try_start_purge: load acquire: relaxed\n"
                                      "try_start_purge: cas acq_rel: release\n"
                                      "try_start_purge: failed cas acquire: relaxed\n"};

// The sizes for a person.  The command is
//
//   test_model_chunks_at_rest large
void check_large_programs() noexcept {
    expect_success("a take beside four passes", run_take<kWhole, 4>);
    expect_success("a release and a take beside four passes", run_release<kWhole, 4>);
    expect_success("two takes beside two passes", run_two_takes<2>, {.executions = 1000000000});
}

}  // namespace

int main() {
    if (is_large_run()) {
        check_large_programs();
        return 0;
    }
    constexpr ::fixy::TextView kRace{"a data race"};
    expect_success("a take beside a pass", run_take<kWhole, 1>);
    expect_success("a take beside two passes", run_take<kWhole, 2>);
    expect_success("a take beside three passes", run_take<kWhole, 3>);
    expect_success("a release and a take beside three passes", run_release<kWhole, 3>);
    expect_success("a take that passes over a chunk", run_pass_over<kWhole>);
    expect_success("a take of a child", run_child<kWhole, 0>);
    expect_success("a take of a child beside its passes", run_child<kWhole, 2>);
    expect_success("two takes beside a pass", run_two_takes<1>);
    expect_failure("a take with no look at the epoch", kRace, run_take<Missing::look_at_epoch, 2>);
    // With two passes this form does not fail.
    expect_failure("a take that compares only the parity", "an edge of a record", run_take<Missing::whole_epoch, 3>);
    expect_failure("a take that reads the epoch second", kRace, run_take<Missing::epoch_first, 2>);
    expect_failure("a take with no look at the step", kRace, run_take<Missing::look_at_step, 1>);
    expect_failure("a take that counts a step of the parent", "a child never gets",
                   run_child<Missing::look_at_process, 0>);
    expect_failure("a release that stores the entry first", kRace, run_release<Missing::edge_before_entry, 2>);
    expect_failure("a refusal that stores the entry first", kRace, run_take<Missing::fields_before_entry, 1>);
    expect_failure("a take that keeps a chunk of a step", "a chunk is lost", run_pass_over<Missing::push_back>);
    expect_orders("Purge.h", kQuestions, run_each_program);
    return 0;
}
