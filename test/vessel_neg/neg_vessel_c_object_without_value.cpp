// Negative compile test.  This file must fail to compile.
//
// A field of a class of the C header has no initializer, because C has none.  So
// an object of such a class that starts with no initializer keeps bytes with no
// value, here in the fields op_index and value.  GCC says nothing, because this
// function reads neither one.  The rule open-field refuses the object.
//
// Expected diagnostic: the finding of the object, which names the class of the C
// header.

#include "../../vessel/torch/vessel_api_typed.h"

int main() {
    CrucibleBoundScalar scalar;
    scalar.slot = 1;
    return scalar.slot == 1 ? 0 : 1;
}
