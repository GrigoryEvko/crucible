// Negative-compile test.  This file must fail to compile.
//
// The arm of a booking takes the proof that a fault of the span runs under
// the lock of its own mapping.  A release is no proof, so the arm of huge
// units needs a kernel that the mint admitted.
//
// Expected diagnostic: no conversion of a KernelVersion to the proof.

#include <foundation/os/PageSource.h>

int main() {
    foundation::os::BookingArm const arm = foundation::os::booking_arm_of(
        foundation::core::ByteCount{std::size_t{4} << 10}, foundation::os::KernelVersion{6, 10, 0});
    return arm == foundation::os::BookingArm::huge_units ? 0 : 1;
}
