// A loop over a channel that states eight places and no sure room.  Its receiver can hold places back
// while it waits for the signal, and nothing tells the proof how many.  So the door refuses the loop,
// also for a period of two items that eight places hold with ease.
//
// The same loop over a channel that states its sure room is the correct twin, which
// test_loop_room.cpp admits.

#include "../period_loop.h"

namespace neg_stage_loop_states_no_room_types {

constexpr int require_live() noexcept {
    ::fixy::concurrent::ensure_loop_live<::period_loop::Loop<::period_loop::EightPlaces, 1, 1>>();
    return 0;
}

}  // namespace neg_stage_loop_states_no_room_types

using namespace neg_stage_loop_states_no_room_types;

int main() { return require_live(); }
