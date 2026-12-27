// Negative compile test. This file must fail to compile.
//
// The position of the op of a dispatch stands in the private word of the result.
// Only the compiled step of a result names it, so a recorded result gives no
// position.

#include <crucible/CrucibleContext.h>

int main() { return crucible::DispatchResult::record().word_.bits() == 0 ? 0 : 1; }
