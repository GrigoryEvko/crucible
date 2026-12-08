// Negative compile test. This file must fail to compile.
//
// The position of the op of a dispatch is a private field.  Only the compiled
// step of a result names it, so a recorded result gives no position.

#include <crucible/CrucibleContext.h>

int main() { return static_cast<int>(crucible::DispatchResult::record().op_index_.raw()); }
