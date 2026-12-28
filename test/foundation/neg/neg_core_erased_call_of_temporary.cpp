// Negative compile test.  This file must fail to compile.
//
// The frame is a temporary, so it ends at the end of the full expression, and the call of
// the next statement would read ended storage.  ErasedCall takes only a frame that a name
// holds.

#include <foundation/core/CallRef.h>

#include <cstdint>

namespace {
struct Frame {
    std::uint64_t count = 0;
};
void run(Frame& frame) noexcept { ++frame.count; }
}  // namespace

int main() {
    foundation::core::ErasedCall const call = foundation::core::ErasedCall::of<&run>(Frame{});
    call();
    return 0;
}
