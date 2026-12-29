// A CallRef is a class of the base, and it is no closure.  So it takes no body of a caller
// into the door run_in_fp_control.
//
// Violation: the body is a CallRef of a closure of this file.  The closure takes an object
// of the caller for writing, so it could leave a View of its own array there.  This closure
// writes nothing.
//
// Expected diagnostic: the twin of the door tells that only a closure of the base is such a
// body.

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
    auto body = [](Holder&) noexcept {};
    ::foundation::core::CallRef<void(Holder&) noexcept> const erased{body};
    ::foundation::os::run_in_fp_control(::foundation::os::FpControlWord::read(), erased, outer);
    return static_cast<int>(outer.note.size());
}
