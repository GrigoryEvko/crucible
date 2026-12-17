// Negative-compile test. This file must fail to compile.
//
// A shard is an unsigned word of 32 or 64 bits, so a sum wraps modulo 2^N
// with no overflow of a signed type.  A sharded cell of a signed word does
// not exist.
//
// Expected diagnostic: the constraints of ShardWordType are not satisfied.

#include <foundation/Sharded.h>

#include <cstdint>

int main() {
    ::foundation::ShardedCell<::foundation::ShardSum, std::int64_t> const cell{};
    static_cast<void>(cell);
    return 0;
}
