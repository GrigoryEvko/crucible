// A body of the door run_in_fp_mode stores no borrow of its own local in a capture.
//
// Violation: the body captures an object of the caller that holds a View, by reference.  It
// could leave a View of its own array there.  The door reads only the types, so this body
// stores an empty View.
//
// Expected diagnostic: the store twin of the door names StoresNoBorrowOutside of
// foundation/core/CaptureStore.h.

#include <foundation/core/FpMode.h>
#include <foundation/core/Region.h>
#include <foundation/os/FpControl.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    Holder outer{};
    ::foundation::os::run_in_fp_mode<::foundation::core::kFpModeIeee>(
        [&outer]() noexcept { outer.note = ::foundation::core::View<int const>{}; });
    return static_cast<int>(outer.note.size());
}
