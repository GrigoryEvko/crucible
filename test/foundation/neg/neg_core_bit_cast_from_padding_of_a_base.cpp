// An empty base holds no byte of its class, and the walk reads each other
// part by its offset.  The member of this class has the same empty base as the
// class, so it cannot share the place of that base: it starts at the offset
// 4, and the first four bytes are padding.  A padding bit of the source would
// become a value bit of the result, so bit_cast refuses the class as its
// source.

#include <foundation/core/Scalar.h>

#include <cstdint>

struct Doors {};
struct WordWithDoors : Doors {
    std::uint32_t word = 0;
};
struct PaddedByBase : Doors {
    WordWithDoors inner{};
};

int main() { return static_cast<int>(foundation::core::bit_cast<std::uint64_t>(PaddedByBase{}) & 1U); }
