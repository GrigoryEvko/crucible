// Negative-compile test.  This file must fail to compile.
//
// Code that holds a Vigil takes the context of the Vigil, and reads the address
// of an output of the matched op through it, outside the doors of the Vigil.
// An address leaves the replay only through the address doors of a mutable
// name of the context, which only the replay state of the Vigil holds.
// Vigil::context() gives a reference to const, so the call does not compile.

#include <crucible/Vigil.h>

#include <crucible/CrucibleContext.h>

[[nodiscard]] crucible::SlotAddress read_through_the_read(crucible::Vigil& vigil) noexcept;

crucible::SlotAddress read_through_the_read(crucible::Vigil& vigil) noexcept {
    return vigil.context().read_output_address(crucible::OutputPosition{0});
}
