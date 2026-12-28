// The door run_in_fp_mode forwards no argument that can keep a borrow of a local of the
// body.
//
// Violation: the argument is an object of the caller that holds a View.  The body writes a
// View of its own array through a second name of the argument.
//
// Expected diagnostic: the store twin of the door names LentArgument of
// foundation/core/CaptureStore.h.

#include <foundation/core/Array.h>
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
        [](Holder& other) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            Holder& second = other;
            second.note = local.view();
        },
        outer);
    return static_cast<int>(outer.note.size());
}
