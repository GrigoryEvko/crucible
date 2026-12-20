// The door and_then of an rvalue Result refuses a function whose result
// borrows a part of the value.
//
// Violation: the function takes the value by value and returns a Result of a
// Ref of it.  The value ends in and_then, so the Ref would name an object
// that ended.
//
// Expected diagnostic: BorrowsNoPart of foundation/core/Choice.h refuses a
// result that borrows a part of the value.  Thus the call finds no door
// and_then.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <cstdint>

namespace core = ::foundation::core;

enum class Code : std::uint8_t {
    closed
};

int main() {
    using Number = core::Result<int, Code>;
    using Kept = core::Result<core::Ref<int>, Code>;
    Kept const kept =
        Number{4}.and_then([](int value) noexcept -> Kept { return Kept{core::erase_brand(core::to(value))}; });
    return kept.is_ok() ? 0 : 1;
}
