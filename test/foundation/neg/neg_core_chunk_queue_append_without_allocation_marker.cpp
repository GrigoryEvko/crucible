// An append to a ChunkQueue takes the allocation capability first, so each
// allocation shows at its call.  A different capability tag is no such value.

#include <foundation/core/ChunkQueue.h>
#include <foundation/effects/Effect.h>

int main() {
    ::foundation::core::ChunkQueue<8, int> queue;
    queue.append(::foundation::effects::testing::test().io, 1);
    return static_cast<int>(queue.size());
}
