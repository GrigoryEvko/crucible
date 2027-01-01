// Negative-compile test.  This file must fail to compile.
//
// GilHeld proves that the calling thread holds the GIL.  A copy of bytes calls
// no constructor, so it would make a proof with no question to the
// interpreter.  The class holds a seal, so it is not trivially copyable, and
// bit_cast refuses it.

#include "../../vessel/torch/gil_proof.h"

#include <fixy/Core.h>

int main() {
    const crucible::vessel::GilHeld forged = ::fixy::bit_cast<crucible::vessel::GilHeld>('\0');
    static_cast<void>(forged);
    return 0;
}
