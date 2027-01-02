// A cut consumes its blocks, so a second cut with one name would find none.  cut takes
// the blocks as an rvalue, and a named object of them cuts nothing.

#include <foundation/core/ChunkQueue.h>
#include <foundation/effects/Effect.h>

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::ChunkQueue<8, int> queue;
    auto blocks = queue.try_take_front_blocks(alloc, 0).expect("a cut of no row takes no block");
    auto const front = blocks.cut();
    return static_cast<int>(front.size());
}
