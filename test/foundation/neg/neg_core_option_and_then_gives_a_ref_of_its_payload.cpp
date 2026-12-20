// The door and_then of an rvalue Option refuses a function whose result
// borrows a part of the payload.
//
// Violation: the function takes the payload by value and returns an Option of
// a Ref of it.  The payload ends in and_then, so the Ref would name an object
// that ended.
//
// Expected diagnostic: BorrowsNoPart of foundation/core/Choice.h refuses a
// result that borrows a part of the payload.  Thus the call finds no door
// and_then.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace core = ::foundation::core;

int main() {
    using Number = core::Option<int>;
    using Kept = core::Option<core::Ref<int>>;
    Kept const kept = Number::some(4).and_then(
        [](int value) noexcept -> Kept { return core::some(core::erase_brand(core::to(value))); });
    return kept.is_some() ? 0 : 1;
}
