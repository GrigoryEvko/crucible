// Negative-compile test.  This file must fail to compile.
//
// The lines of a stream ring reach their items through bytes (foundation/core/StreamLines.h).
// Only a constructor of a sum writes its tag, so a copy of bytes into a cell would make a sum
// that no constructor made.  The ring of a wire gives an Option the other layout
// (fixy/concurrent/WireRing.h).
//
// Expected diagnostic: the constraint of the ring refuses a value with the tag of a sum.

#include <fixy/Core.h>
#include <fixy/concurrent/StreamRing.h>

#include <cstdint>

namespace {

struct Owner final {};

}  // namespace

int main() { return fixy::concurrent::StreamRing<fixy::Option<std::uint64_t>, 8, Owner>::capacity() == 8 ? 0 : 1; }
