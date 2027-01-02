// A loop whose sender pushes nine items into a lane of eight cells, while its receiver takes one of
// them and then waits for the signal of the sender.  The receiver gives its places back after each
// second pop, so the lane stays full and both processes wait.  The door counts seven sure places.  It
// refuses the loop, although the lane has a cell for each item that the receiver did not take.
//
// The loop with eight items is the correct twin, which test_loop_room.cpp admits and runs.

#include "../period_loop.h"

namespace neg_stage_loop_counts_a_place_held_back_types {

constexpr int require_live() noexcept {
    ::fixy::concurrent::ensure_loop_live<::period_loop::Loop<::period_loop::Ring<1, 8>, 1, 8>>();
    return 0;
}

}  // namespace neg_stage_loop_counts_a_place_held_back_types

using namespace neg_stage_loop_counts_a_place_held_back_types;

int main() { return require_live(); }
