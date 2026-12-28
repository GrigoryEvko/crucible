// A CallRef is a class of the base, and it is no closure.  So it takes no body of a caller
// into the door run_in_fp_control.
//
// Violation: the body is a CallRef of a closure of this file.  The closure writes a View of
// its own array into an object of the caller.
//
// Expected diagnostic: the twin of the door tells that only a closure of the base is such a
// body.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Region.h>
#include <foundation/os/FpControl.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    Holder outer{};
    auto store = [](Holder& other) noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        Holder& second = other;
        second.note = local.view();
    };
    ::foundation::core::CallRef<void(Holder&) noexcept> const erased{store};
    ::foundation::os::run_in_fp_control(::foundation::os::FpControlWord::read(), erased, outer);
    return static_cast<int>(outer.note.size());
}
