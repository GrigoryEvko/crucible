// Negative-compile test.  This file must fail to compile.
//
// The proof that a replay compares its tensors comes only from mint_compared_tensors, so its
// constructor is private.
//
// Expected diagnostic: the constructor of the proof is private within this context.

#include <crucible/CrucibleContext.h>

int main() {
    crucible::ComparedTensors const compared = crucible::ComparedTensors();
    static_cast<void>(compared);
    return 0;
}
