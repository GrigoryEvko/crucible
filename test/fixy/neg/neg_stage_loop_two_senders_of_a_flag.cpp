// A loop where two processes set one flag in one period.  The order of the two stores depends on the
// schedule, so the one can replace the other.  The door admits one sender for each cell.
//
// The loop with the first sender alone is the correct twin, which test_loop_room.cpp admits and runs.

#include "../period_loop.h"

namespace neg_stage_loop_two_senders_of_a_flag_types {

constexpr int require_live() noexcept {
    ::fixy::concurrent::ensure_loop_live<::period_loop::TwoSenderLoop>();
    return 0;
}

}  // namespace neg_stage_loop_two_senders_of_a_flag_types

using namespace neg_stage_loop_two_senders_of_a_flag_types;

int main() { return require_live(); }
