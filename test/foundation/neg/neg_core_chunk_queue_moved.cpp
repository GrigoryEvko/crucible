// A ChunkQueue does not move, so no code reads a queue after a move of it.
// take_front gives rows to a new queue, and each of the two stays in its place.

#include <foundation/core/ChunkQueue.h>
#include <foundation/effects/Effect.h>

#include <utility>

int main() {
    ::foundation::core::ChunkQueue<8, int> queue;
    queue.append(::foundation::effects::testing::test().alloc, 1);
    auto const moved = std::move(queue);
    return static_cast<int>(moved.size() + queue.size());
}
