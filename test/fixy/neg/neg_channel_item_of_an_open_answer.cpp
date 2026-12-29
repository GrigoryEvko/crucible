// Negative-compile test.  This file must fail to compile.
//
// The code asks for the item of a receive that does not wait, and it reads no value as the end.  So
// it would stop at an empty ring, and lose each later item of the stream.  item_before_the_end takes
// only the answer of a receive that waited (fixy/concurrent/ChannelEnd.h).
//
// Expected diagnostic: the deleted overload for an answer that can be RingEmpty.

#include <fixy/concurrent/ChannelEnd.h>

namespace {
[[nodiscard]] ::fixy::concurrent::Received<int> try_receive() noexcept { return ::fixy::concurrent::RingEmpty{}; }
}  // namespace

int main() { return ::fixy::concurrent::item_before_the_end(try_receive()).is_none() ? 1 : 0; }
