// A body of the frame door with_view of a GrowText captures the text and
// appends to it, which can move the characters that the body reads.  The arm
// gate of the door refuses a body that reaches a writer of a GrowText.

#include <foundation/core/Grow.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace core = ::foundation::core;

int main() {
    core::GrowText text = core::mint_grow_text(64);
    std::size_t const seen = text.with_view([&text](core::TextView characters) noexcept {
        text.append(::foundation::effects::testing::test().alloc, 'd').expect("the text is below its maximum");
        return characters.size();
    });
    return static_cast<int>(seen);
}
