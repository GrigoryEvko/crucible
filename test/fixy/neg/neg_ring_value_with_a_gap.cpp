// Negative compile test.  This file must fail to compile.
//
// A push copies the bytes of a value into a cell.  The bytes of a gap have no
// name, so the push would hand to the other thread what an earlier value left
// there.  The capacity is a power of two, so only the value clause can refuse
// the ring.

#include <fixy/concurrent/MpscRing.h>

#include <cstdint>

namespace {
struct WithGap {
    std::uint8_t tag = 0;
    std::uint32_t word = 0;
};
}  // namespace

int main() { return sizeof(::fixy::concurrent::MpscRing<WithGap, 8, void>) == 0 ? 1 : 0; }
