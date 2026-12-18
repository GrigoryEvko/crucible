// Negative-compile test. This file must fail to compile.
//
// A draw of a random stream counts by the global index of an element of the
// op.  A grain of a split, a shard or a worker index is no element, so a draw
// at a grain does not exist: its values would change with the split of the
// work.
//
// Expected diagnostic: no conversion from GrainId to RandomElement.

#include <foundation/core/RandomStream.h>
#include <foundation/core/Reduce.h>

#include <cstdint>

int main() {
    ::foundation::core::RandomStream const stream = ::foundation::core::mint_random_stream(
        ::foundation::core::RandomSeed{1}, ::foundation::core::RandomRegion{2}, ::foundation::core::RandomOp{3});
    std::uint32_t const word = stream.word(::foundation::core::GrainId{4});
    static_cast<void>(word);
    return 0;
}
