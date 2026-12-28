// An assignment of a ChunkQueue would allocate with no allocation capability at
// its call, so a queue takes no assignment.

#include <foundation/core/ChunkQueue.h>

int main() {
    ::foundation::core::ChunkQueue<8, int> const queue;
    ::foundation::core::ChunkQueue<8, int> target;
    target = queue;
    return static_cast<int>(target.size());
}
