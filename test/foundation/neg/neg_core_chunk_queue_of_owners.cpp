// A read of a ChunkQueue gives a copy of the bytes of an element, so a column
// holds no owner.

#include <foundation/core/ChunkQueue.h>
#include <foundation/core/Ref.h>

int main() {
    // The size is the one use of the type.
    static_cast<void>(sizeof(foundation::core::ChunkQueue<8, foundation::core::Box<int>>));
    return 0;
}
