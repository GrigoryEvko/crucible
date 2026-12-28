// Negative compile test.  This file must fail to compile.
//
// The function reads a frame of 64 bytes, and the frame of the call holds 8.  A thread
// that ran the function would read past its frame.  ErasedCall takes the two together, and
// a function of another frame is no function of this one.
//
// Expected diagnostic: the constraint FrameFunction is not satisfied.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>

#include <cstdint>

namespace {
struct SmallFrame {
    std::uint64_t count = 0;
};
struct LargeFrame {
    foundation::core::FixedArray<std::uint64_t, 8> counts{};
};
void run_large(LargeFrame& frame) noexcept { frame.counts.set(foundation::core::index<7>(), std::uint64_t{1}); }
}  // namespace

int main() {
    SmallFrame small{};
    foundation::core::ErasedCall const call = foundation::core::ErasedCall::of<&run_large>(small);
    call();
    return static_cast<int>(small.count);
}
