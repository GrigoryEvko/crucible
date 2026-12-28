// Negative compile test.  This file must fail to compile.
//
// The second pin takes the name of the first one.  The first mask would come back at the
// assignment, and the end of the second pin would then set the mask between the two pins.
// So a held pin has no assignment (HeldAffinity of fixy/os/Sched.h).

#include <fixy/os/Sched.h>

namespace {
void take_second_pin(::fixy::sched::HeldAffinity& first, ::fixy::sched::HeldAffinity second) noexcept {
    first = static_cast<::fixy::sched::HeldAffinity&&>(second);
}
}  // namespace

int main() {
    static_cast<void>(&take_second_pin);
    return 0;
}
