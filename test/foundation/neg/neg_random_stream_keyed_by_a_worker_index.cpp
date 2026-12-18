// Negative-compile test. This file must fail to compile.
//
// The key of a random stream is the seed, the region and the op, each of its
// own strong type.  A raw word, such as the index of the worker that runs a
// draw, is no op, so a stream that a worker index keys does not exist: its
// values would change with the thread that runs the work.
//
// Expected diagnostic: the constraints of RandomStreamKey are not satisfied.

#include <foundation/core/RandomStream.h>

#include <cstdint>

int main() {
    std::uint32_t const worker_index = 3;
    ::foundation::core::RandomStream const stream = ::foundation::core::mint_random_stream(
        ::foundation::core::RandomSeed{1}, ::foundation::core::RandomRegion{2}, worker_index);
    static_cast<void>(stream);
    return 0;
}
