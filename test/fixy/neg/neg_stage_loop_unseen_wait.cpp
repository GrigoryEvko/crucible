// A stage whose tag names a cell that it waits on, in a loop with no receive from that cell.  The proof
// of the loop would not see the wait.  The loop that names the cell is the correct twin, which
// test_loop_room.cpp admits.

#include "../memory_loop.h"

namespace neg_stage_loop_unseen_wait_types {

constexpr int require_live() noexcept {
    ::fixy::concurrent::ensure_loop_live<::memory_loop::UnseenWait>();
    return 0;
}

}  // namespace neg_stage_loop_unseen_wait_types

using namespace neg_stage_loop_unseen_wait_types;

int main() { return require_live(); }
