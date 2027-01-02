// A refused append leaves the row out of the queue.  So a caller of try_append reads
// its result, and a call that drops the result does not compile.

#include <foundation/core/ChunkQueue.h>
#include <foundation/effects/Effect.h>

int main() {
    ::foundation::core::ChunkQueue<8, int> queue;
    queue.try_append(::foundation::effects::testing::test().alloc, 1);
    return static_cast<int>(queue.size());
}
