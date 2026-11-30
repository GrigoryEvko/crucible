// A temporary input of reads() of fixy/concurrent/Spawn.h after a named one
// ends with the full expression of the declaration, and the Reads of the
// result names it.  So the call binds to the deleted twin, which refuses it.

#include "../parallel_loop_rig.h"

namespace rig = ::parallel_loop_rig;

int main() {
    ::fixy::HeapArray<rig::Word> const items = rig::make_items();
    ::fixy::View<rig::Word const> const first = items.view();
    [[maybe_unused]] auto inputs = ::fixy::spawn::reads(first, items.view());
    return 0;
}
