// Negative compile test.  This file must fail to compile.
//
// The function gives back the call of its own frame, and the frame ends with the
// function.  An ErasedCall borrows its frame (the lifetime mark of of), so the borrow does
// not leave the function.

#include <foundation/core/CallRef.h>

#include <cstdint>

namespace {
struct Frame {
    std::uint64_t count = 0;
};
void run(Frame& frame) noexcept { ++frame.count; }

[[nodiscard]] foundation::core::ErasedCall call_of_a_local() noexcept {
    Frame frame{};
    return foundation::core::ErasedCall::of<&run>(frame);
}
}  // namespace

int main() {
    call_of_a_local()();
    return 0;
}
