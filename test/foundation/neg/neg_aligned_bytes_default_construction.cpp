// A block has no public default constructor, so a caller holds an empty block
// only after a move, and some() of each block that a mint gave is a full
// Option.  A holder of no block holds an Option of a block.

#include <foundation/AlignedBytes.h>

int main() {
    ::foundation::AlignedBytes<64> const block{};
    return block.size() == 0 ? 0 : 1;
}
