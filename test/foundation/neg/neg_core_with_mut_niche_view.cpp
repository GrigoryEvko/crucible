// The frame door of an Option of a View.  A View can keep a borrow of a local of
// the arm (LentElement of foundation/core/CaptureStore.h), so the door refuses the
// payload.  The niche of a View does not state that no door builds its empty value,
// so a write through the RefMut could also make a full Option read as empty.

#include <foundation/core/Region.h>

int main() {
    ::foundation::core::Option<::foundation::core::View<int>> option{::foundation::core::none};
    option.with_mut([](auto) noexcept {}, [] noexcept {});
    return 0;
}
