// The door or_else of an rvalue Result refuses a function whose result can
// borrow a part of the error.
//
// Violation: the function returns a Result whose error is a Ref of a Fault,
// the type of the error.  The error ends in or_else, so a Ref of that type
// could name an object that ended.  The Ref names a global Fault, so only the
// type test of the door refuses the call.
//
// Expected diagnostic: BorrowsNoPart of foundation/core/Choice.h refuses a
// result that borrows a part of the error.  Thus the call finds no door
// or_else.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace core = ::foundation::core;

namespace {
struct FaultBrand final {};
struct Fault {
    using brand_type = FaultBrand;
    int code = 0;
};
inline Fault const fallback_fault{};
using Kept = core::Result<int, core::Ref<Fault const, FaultBrand>>;
}  // namespace

int main() {
    Kept const kept = core::Result<int, Fault>{core::err(Fault{1})}.or_else(
        [](Fault /*fault*/) noexcept -> Kept { return Kept{core::err(core::to(fallback_fault))}; });
    return kept.is_ok() ? 0 : 1;
}
