// The writer of a ChunkQueue is the code that reaches it as an object that is
// not const, so a reader of a const queue appends nothing.

#include <foundation/core/ChunkQueue.h>
#include <foundation/effects/Effect.h>

int main() {
    ::foundation::core::ChunkQueue<8, int> const queue;
    queue.append(::foundation::effects::testing::test().alloc, 1);
    return static_cast<int>(queue.size());
}
