// The detect stage waits for the room of the regions, which is a cell of the build stage.  The process of
// the detect stage in the loop of the pipeline has no receive from that cell, so the door of the wait
// refuses its context.  The same wait in the context of the build stage is the correct twin, which
// src/BackgroundThread.cpp holds.

#include <crucible/BackgroundThread.h>

#include <cstdint>

namespace neg_rows_wait_of_another_stage_types {

struct Taker final {};
struct Giver final {};
using Regions = ::crucible::RowsInFlight<Taker, Giver, ::crucible::RegionRowLimit>;

inline void wait_in(::crucible::PipelineStageCtx<::crucible::DetectStage> const& ctx, Regions const& regions) noexcept {
    regions.wait_for_room(ctx, Taker{}, std::uint64_t{1}, [](auto const&, Regions const&) noexcept {});
}

}  // namespace neg_rows_wait_of_another_stage_types

int main() { return 0; }
