// The door run_in_fp_control runs the jobs of a pool, and it takes only a closure that the
// base wrote.
//
// Violation: the body is a closure of this file.  The door gives it an object of the caller
// as an lvalue, so it could leave a View of its own array there.  This body writes nothing.
//
// Expected diagnostic: the twin of the door tells that only a closure of the base is such a
// body.

#include <foundation/core/Region.h>
#include <foundation/os/FpControl.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    Holder outer{};
    ::foundation::os::run_in_fp_control(::foundation::os::FpControlWord::read(), [](Holder&) noexcept {}, outer);
    return static_cast<int>(outer.note.size());
}
