// Negative-compile test.  This file must fail to compile.
//
// The lookup of the recorder of one op gives a Ref that nothing ties to the slot of its Vigil.  Only
// with_recorder calls it, and with_recorder lends the recorder to a body.

#include "../../vessel/torch/vigil_slots.h"

int main() {
    auto const recorder = crucible::vessel::RecorderDoor::find_(crucible::vessel::ThreadOfOp{});
    return recorder.is_none() ? 0 : 1;
}
