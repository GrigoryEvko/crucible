// The frame door with_view of a GrowText refuses a body that gives the
// TextView of the characters out of the frame.
//
// Violation: the body returns the TextView that the door lends.  The next
// append can move the characters, so the view would name freed storage.
//
// Expected diagnostic: BorrowsOnlyFromCalls of foundation/core/Choice.h refuses the
// result, which holds an address.  Thus the call takes the deleted twin of
// with_view, which gives the reason.

#include <foundation/core/Grow.h>
#include <foundation/core/Text.h>

int main() {
    auto text = ::foundation::core::mint_grow_text(64);
    ::foundation::core::TextView const kept =
        text.with_view([](::foundation::core::TextView characters) noexcept { return characters; });
    return static_cast<int>(kept.size());
}
