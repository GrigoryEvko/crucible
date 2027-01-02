#pragma once

// The bounds of the records of one op, and the records of an op that has more tensors
// than a frame of the record stack holds (OpRecordStack of crucible/ValidatedOp.h).
//
// A frame holds the records of a usual op.  The first tensor that finds no slot in its
// frame opens a run here (WideRecords::add).  The run takes the records of the frame
// first and then each later one, so the records of an op are always in one run, as the
// metadata log takes them.
//
// An op can run other ops between its inputs and its outputs, and such an op can be wide
// too.  So the runs of the open ops are a stack.  The run of the innermost op is the last
// one, and it ends before the op around it adds its next record.
//
// The runs share one block of the heap.  The block doubles when it is full, and it ends
// with the last run.  So a Vigil holds no memory for wide ops between two of them.  The
// block comes from the allocation of the Vigil, on the thread that records.  When the
// host gives no memory, the run ends and the op stays out of the recording, as an op that
// the trust ladder refuses.
//
// A usual op calls none of these functions.  Only the thread that holds the producer claim
// of the Vigil calls them.

#include <crucible/TensorMeta.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/contracts/Pre.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible {

// The most inputs and the most outputs of one op: each port that a source and an
// edge can name (StorageSource::MOST_PORTS of crucible/Types.h).  The trust ladder
// refuses an entry with more of either (entry_is_well_formed), and so do the build of
// a region and the load of an image.
inline constexpr uint16_t kMaxOpInputs = StorageSource::MOST_PORTS;
inline constexpr uint16_t kMaxOpOutputs = StorageSource::MOST_PORTS;
inline constexpr uint32_t kMaxOpRecords = uint32_t{kMaxOpInputs} + uint32_t{kMaxOpOutputs};

// The counts of the records of one op: its inputs, and its outputs after
// them in the run of its records.
struct OpRecordCounts {
    uint16_t inputs = 0;
    uint16_t outputs = 0;

    [[nodiscard]] constexpr uint32_t total() const noexcept { return uint32_t{inputs} + outputs; }
};

// The side of an op on which a record stands.
enum class RecordSide : uint8_t {
    input,
    output,
};

// The records of one op in a block of the heap.  The object owns the block, and it has no
// operation that writes a record.  So a ValidatedOp borrows the records from it with no
// writer beside the op, as from a Sealed list (mint_validated_op of crucible/ValidatedOp.h).
class OpRecordBlock final {
public:
    // The runs of the record stack lend their block to the op and take it back, so the block is
    // handed on.
    using Block = ::fixy::HeapArray<TensorMeta, ::fixy::HandedOn>;

    // Takes a block whose records from first on, count of them, are the ones of the op.  O(1).
    OpRecordBlock(Block&& block, uint32_t first, uint32_t count) noexcept
        : block_{std::move(block)}, first_{first}, count_{count} {
        CRUCIBLE_PRE(block_.view().window(first, count).is_some());
    }

    OpRecordBlock(OpRecordBlock const&) = delete("the block has one owner");
    OpRecordBlock& operator=(OpRecordBlock const&) = delete("the block has one owner");

    // The records of the op.  O(1).
    [[nodiscard]] ::fixy::View<TensorMeta const> view() const& noexcept {
        return block_.view().window(first_, count_).expect("the constructor made sure of the window");
    }
    void view() const&& = delete("a temporary block ends at the end of the full expression");

    // The block again, after the end of the op.  O(1).
    [[nodiscard]] Block give_back() && noexcept { return std::move(block_); }

private:
    Block block_;
    uint32_t first_ = 0;
    uint32_t count_ = 0;
};

class WideRecords final {
public:
    // What add did with a record.
    enum class Added : uint8_t {
        // The run of the op holds the record.
        kept,
        // The op has kMaxOpInputs inputs or kMaxOpOutputs outputs already, and its run stays.
        past_the_ports,
        // The host gives no memory, or kMostRuns wide ops are open.  The op has no run any more.
        refused,
    };

    // The most wide ops that are open at one time, each one inside of the one before it.
    static constexpr std::size_t kMostRuns = 8;

    WideRecords() noexcept = default;
    WideRecords(WideRecords const&) = delete("a run has one owner, the record stack of its Vigil");
    WideRecords& operator=(WideRecords const&) = delete("a run has one owner, the record stack of its Vigil");

    // True when the op of this depth has a run.  O(1).
    [[nodiscard]] bool has_run(OpDepth depth) const noexcept {
        return open_runs_ != 0 && runs_.at(last_index_()).depth == depth;
    }

    // add for the usual tensor of a wide op: the op has the last run, the block has room for
    // one record more, and so has the side.  Else false with no change, and add does the work.
    // The cost of one copy of a record.
    [[nodiscard]] CRUCIBLE_INLINE bool try_add_in_room(OpDepth depth, RecordSide side,
                                                       TensorMeta const& meta) noexcept {
        if (!has_run(depth)) return false;
        Run run = runs_.at(last_index_());
        const uint32_t place = run.first + run.counts.total();
        if (place >= records_.size() || !run.takes_one_more(side)) return false;
        records_.set(place, meta);
        ++(side == RecordSide::input ? run.counts.inputs : run.counts.outputs);
        runs_.set(last_index_(), run);
        return true;
    }

    // Puts a record behind the others of its side.  The first record of an op opens its run with
    // the held records of its frame, whose counts are held_counts.  Each input comes before the
    // first output.  A run of a deeper op that is still there ends first: its op raised.
    // Complexity: O(1) amortized, and the held records for the first one.
    [[nodiscard]] CRUCIBLE_NOINLINE Added add(::foundation::effects::Alloc allocation, OpDepth depth, RecordSide side,
                                              TensorMeta const& meta, ::fixy::View<TensorMeta const> held,
                                              OpRecordCounts held_counts) noexcept;

    // The records that the block has room for, and zero with no run.  O(1).
    [[nodiscard]] std::size_t room() const noexcept { return records_.size(); }

    // The counts of the run of this op, and the records of its inputs.  The op has a run.  O(1).
    [[nodiscard]] OpRecordCounts counts(OpDepth depth) const noexcept { return run_of_(depth).counts; }
    [[nodiscard]] ::fixy::View<TensorMeta const> inputs(OpDepth depth) const noexcept {
        const Run run = run_of_(depth);
        return records_.view().window(run.first, run.counts.inputs).expect("the block holds each record of a run");
    }

    // body(records) with the OpRecordBlock of the run of this op, and then the end of the run.
    // The op has a run, and it is the last one.  The body adds no record.  The cost of body.
    template <class Body>
        requires std::is_nothrow_invocable_v<Body&&, OpRecordBlock const&>
    [[nodiscard]] auto with_last_run(OpDepth depth, Body&& body) noexcept {
        const Run run = run_of_(depth);
        OpRecordBlock records{std::move(records_), run.first, run.counts.total()};
        auto result = static_cast<Body&&>(body)(::fixy::as_const(records));
        records_ = std::move(records).give_back();
        end_runs(depth);
        return result;
    }

    // Ends the run of the op of this depth and each deeper one.  The block ends with the last run.
    // Complexity: O(the runs that end).
    CRUCIBLE_COLD void end_runs(OpDepth depth) noexcept;

private:
    // The records of one op: the position of the first one in the block, their counts, and the
    // depth of the op.
    struct Run final {
        uint32_t first = 0;
        OpRecordCounts counts{};
        OpDepth depth{};
        ::fixy::FixedArray<uint8_t, 2> pad{};

        // True when the side has a port for one record more.  The outputs follow the inputs in
        // one run, so no input comes after an output.
        [[nodiscard]] bool takes_one_more(RecordSide side) const noexcept {
            return side == RecordSide::input ? counts.inputs < kMaxOpInputs && counts.outputs == 0
                                             : counts.outputs < kMaxOpOutputs;
        }
    };

    // The index of the last run.  One run is open.
    [[nodiscard]] ::fixy::Index<kMostRuns> last_index_() const noexcept {
        return ::fixy::Index<kMostRuns>::check(open_runs_ - 1).expect("at most kMostRuns runs are open");
    }

    // The run of the op of this depth, which is the last one.
    [[nodiscard]] Run run_of_(OpDepth depth) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(has_run(depth));
        return runs_.at(last_index_());
    }

    // The records of all runs.
    [[nodiscard]] uint32_t count_held_() const noexcept {
        if (open_runs_ == 0) return 0;
        const Run last = runs_.at(last_index_());
        return last.first + last.counts.total();
    }

    // Makes room for count records in the block.  False when the host gives no memory, and the
    // block stays as it was.  Linear in the held records.
    [[nodiscard]] bool make_room_(::foundation::effects::Alloc allocation, std::size_t count) noexcept;

    OpRecordBlock::Block records_{};
    // The open runs, the outermost one first, and their count.
    ::fixy::FixedArray<Run, kMostRuns> runs_{};
    std::size_t open_runs_ = 0;
};

}  // namespace crucible
