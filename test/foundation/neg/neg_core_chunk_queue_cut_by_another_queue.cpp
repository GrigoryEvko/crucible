// The blocks of a cut name their queue.  With a cut that takes a queue and the blocks, the
// blocks of the left queue would cut the right one at the position of the left one, and
// nothing would report it.  So no queue takes the blocks, and only the blocks cut.

#include <foundation/core/ChunkQueue.h>
#include <foundation/effects/Effect.h>

#include <utility>

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::ChunkQueue<8, int> left;
    ::foundation::core::ChunkQueue<8, int> right;
    auto blocks = left.try_take_front_blocks(alloc, 0).expect("a cut of no row takes no block");
    auto const front = right.cut(std::move(blocks));
    return static_cast<int>(front.size());
}
