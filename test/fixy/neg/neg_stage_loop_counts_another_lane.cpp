// A loop whose sender pushes six items into a ring of two lanes of four cells, while its receiver
// takes one of them and then waits for the signal of the sender.  One process sends, so it holds one
// lane, and its sixth push finds this lane full.  The door counts the four cells of one lane.  It
// refuses the loop, although the ring has eight cells.
//
// The loop with five items is the correct twin, which test_loop_room.cpp admits and runs.

#include "../period_loop.h"

namespace neg_stage_loop_counts_another_lane_types {

constexpr int require_live() noexcept {
    ::fixy::concurrent::ensure_loop_live<::period_loop::Loop<::period_loop::Ring<2, 4>, 1, 5>>();
    return 0;
}

}  // namespace neg_stage_loop_counts_another_lane_types

using namespace neg_stage_loop_counts_another_lane_types;

int main() { return require_live(); }
