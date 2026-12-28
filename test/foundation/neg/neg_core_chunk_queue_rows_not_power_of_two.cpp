// The place of a row in its chunk is a mask of its position, so the rows of a
// chunk are a power of two.

#include <foundation/core/ChunkQueue.h>

int main() {
    // The size is the one use of the type.
    static_cast<void>(sizeof(foundation::core::ChunkQueue<12, int>));
    return 0;
}
