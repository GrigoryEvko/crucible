// Negative compile test. This file must fail to compile.
//
// A recorded result of a dispatch gives no compiled step, so it gives no
// position of an op.  A constant read of the step of a recorded result ends
// the constant evaluation at the expect of the empty Option.

#include <crucible/CrucibleContext.h>

namespace {

[[maybe_unused]] constexpr crucible::OpIndex witness =
    crucible::DispatchResult::record().compiled().expect("a recorded op has no compiled step").op_index().value();

}  // namespace

int main() { return 0; }
