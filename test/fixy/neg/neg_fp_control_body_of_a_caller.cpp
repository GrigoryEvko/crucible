// The door run_in_fp_control runs the jobs of a pool, and it takes only a closure that the
// base wrote.
//
// Violation: the body is a closure of this file.  It writes a View of its own array into an
// object of the caller, which the door gives it as an lvalue.
//
// Expected diagnostic: the twin of the door tells that only a closure of the base is such a
// body.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/os/FpControl.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    Holder outer{};
    ::foundation::os::run_in_fp_control(
        ::foundation::os::FpControlWord::read(),
        [](Holder& other) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            Holder& second = other;
            second.note = local.view();
        },
        outer);
    return static_cast<int>(outer.note.size());
}
