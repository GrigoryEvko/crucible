// Negative-compile test.  This file must fail to compile.
//
// The item of the shape holds a View.  The chunks go to another thread, and the owner of the text can end it
// before the reader reads the item (an item of a chunk of fixy/concurrent/ChunkRing.h).
//
// Expected diagnostic: the item is no ChunkItem.

#include <fixy/Core.h>
#include <fixy/concurrent/ChunkLoop.h>

struct Letter final {
    ::fixy::View<int const> text{};
};

int main() {
    namespace cc = ::fixy::concurrent;
    [[maybe_unused]] cc::ChunksOf<Letter, cc::ChunkBytes{256}, cc::MostChunks{4}> const shape{};
    return 0;
}
