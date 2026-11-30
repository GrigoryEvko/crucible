// A temporary input of reads() of fixy/concurrent/Spawn.h ends with the full
// expression of the declaration, and the Reads of the result names it.  So a
// temporary View binds to the deleted twin, which refuses it.

#include "../parallel_loop_rig.h"

namespace rig = ::parallel_loop_rig;

int main() {
    ::fixy::HeapArray<rig::Word> const items = rig::make_items();
    [[maybe_unused]] auto inputs = ::fixy::spawn::reads(items.view());
    return 0;
}
