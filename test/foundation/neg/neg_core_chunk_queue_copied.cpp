// A copy of a ChunkQueue would allocate with no allocation capability at its
// call, so a queue does not copy.

#include <foundation/core/ChunkQueue.h>

int main() {
    ::foundation::core::ChunkQueue<8, int> const queue;
    auto const copy = queue;
    return static_cast<int>(copy.size());
}
