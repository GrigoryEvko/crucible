// A switch of the plan that starts the next pool before it ends the old one, in the storage of one pool.
// Two contents would stand in one place, so the door of the loop refuses it.  The switch with two places
// is the correct twin, which test_loop_room.cpp admits.

#include "../memory_loop.h"

namespace neg_stage_loop_second_content_types {

constexpr int require_live() noexcept {
    ::fixy::concurrent::ensure_loop_live<::memory_loop::SwitchOfPools<1>>();
    return 0;
}

}  // namespace neg_stage_loop_second_content_types

using namespace neg_stage_loop_second_content_types;

int main() { return require_live(); }
