// The cold bodies of crucible/OpRecords.h: the growth and the end of the runs of wide ops.

#include <crucible/OpRecords.h>

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible {

namespace {

// The records of the first block.  A block doubles from there, so an op of kMaxOpRecords
// records takes eight blocks one after the other.
inline constexpr std::size_t kFirstBlock = 64;

}  // namespace

bool WideRecords::make_room_(::foundation::effects::Alloc allocation, std::size_t count) noexcept {
    if (count <= records_.size()) return true;
    const std::size_t room = ::fixy::max(count, ::fixy::max(kFirstBlock, 2 * records_.size()));
    CRUCIBLE_LET_ELSE(
        fresh, ::fixy::try_mint_heap_array<TensorMeta>(allocation, ::fixy::ElementCount{room}, TensorMeta{}), false);
    records_ =
        ::fixy::with_mut(std::move(fresh), [held = records_.view().prefix_up_to(count_held_())](auto run) noexcept {
            ::fixy::copy(::fixy::take_window(std::move(run), 0, held.size()).expect("the new block is the larger one"),
                         held)
                .expect("the window has the count of the held records");
        });
    return true;
}

WideRecords::Added WideRecords::add(::foundation::effects::Alloc allocation, OpDepth depth, RecordSide side,
                                    TensorMeta const& meta, ::fixy::View<TensorMeta const> held,
                                    OpRecordCounts held_counts) noexcept {
    end_runs(depth.nested());
    if (!has_run(depth)) {
        CRUCIBLE_PRE(held.size() == held_counts.total());
        if (open_runs_ == kMostRuns) return Added::refused;
        const uint32_t first = count_held_();
        if (!make_room_(allocation, std::size_t{first} + held.size() + 1)) return Added::refused;
        ++open_runs_;
        runs_.set(last_index_(), Run{.first = first, .counts = held_counts, .depth = depth});
        uint32_t place = first;
        for (TensorMeta const& record : held)
            records_.set(place++, record);
    }
    const Run run = run_of_(depth);
    // An input after an output is a defect of the caller, and no full side.
    CRUCIBLE_FATAL_INVARIANT(side == RecordSide::output || run.counts.outputs == 0);
    if (!run.takes_one_more(side)) return Added::past_the_ports;
    if (!make_room_(allocation, std::size_t{run.first} + run.counts.total() + 1)) {
        end_runs(depth);
        return Added::refused;
    }
    const bool is_added = try_add_in_room(depth, side, meta);
    CRUCIBLE_FATAL_INVARIANT(is_added);
    return Added::kept;
}

void WideRecords::end_runs(OpDepth depth) noexcept {
    while (open_runs_ != 0 && runs_.at(last_index_()).depth >= depth)
        --open_runs_;
    if (open_runs_ == 0) records_ = ::fixy::HeapArray<TensorMeta>{};
}

}  // namespace crucible
