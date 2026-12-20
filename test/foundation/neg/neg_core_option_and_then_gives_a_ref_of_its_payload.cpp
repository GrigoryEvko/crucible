// The door and_then of an rvalue Option refuses a function whose result can
// borrow a part of the payload.
//
// Violation: the function returns an Option of a Ref of a Length, the type of
// the payload.  The payload ends in and_then, so a Ref of that type could
// name an object that ended.  The Ref names a global Length, so only the
// type test of the door refuses the call.
//
// Expected diagnostic: BorrowsNoPart of foundation/core/Choice.h refuses a
// result that borrows a part of the payload.  Thus the call finds no door
// and_then.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace core = ::foundation::core;

namespace {
struct LengthBrand final {};
struct Length {
    using brand_type = LengthBrand;
    int meters = 0;
};
inline Length const fallback_length{};
using Kept = core::Option<core::Ref<Length const, LengthBrand>>;
}  // namespace

int main() {
    Kept const kept = core::Option<Length>::some(Length{4}).and_then(
        [](Length /*length*/) noexcept -> Kept { return core::some(core::to(fallback_length)); });
    return kept.is_some() ? 0 : 1;
}
