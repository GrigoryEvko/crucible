// The door or_else of an rvalue Result refuses a function whose result
// borrows a part of the error.
//
// Violation: the function takes the error by value and returns a Result
// whose error is a Ref of it.  The error ends in or_else, so the Ref would
// name an object that ended.
//
// Expected diagnostic: BorrowsNoPart of foundation/core/Choice.h refuses a
// result that borrows a part of the error.  Thus the call finds no door
// or_else.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <cstdint>

namespace core = ::foundation::core;

enum class Code : std::uint8_t {
    closed
};

int main() {
    using Number = core::Result<int, Code>;
    using Kept = core::Result<int, core::Ref<Code>>;
    Kept const kept = Number{core::err(Code::closed)}.or_else(
        [](Code code) noexcept -> Kept { return Kept{core::err(core::erase_brand(core::to(code)))}; });
    return kept.is_ok() ? 0 : 1;
}
