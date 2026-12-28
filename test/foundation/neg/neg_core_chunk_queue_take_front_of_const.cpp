// take_front moves chunks out of a ChunkQueue, so a const queue does not give its
// front.

#include <foundation/core/ChunkQueue.h>
#include <foundation/effects/Effect.h>

int main() {
    ::foundation::core::ChunkQueue<8, int> const queue;
    auto const front = queue.take_front(::foundation::effects::testing::test().alloc, 0);
    return static_cast<int>(front.size());
}
