// The door run_in_fp_mode forwards no argument that can keep a borrow of a local of the
// body.
//
// Violation: the argument is an object of the caller that holds a View.  The body could leave
// a View of its own array there.  The door reads only the types, so this body writes nothing.
//
// Expected diagnostic: the store twin of the door names LentArgument of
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
    ::foundation::os::run_in_fp_mode<::foundation::core::kFpModeIeee>([](Holder&) noexcept {}, outer);
    return static_cast<int>(outer.note.size());
}
