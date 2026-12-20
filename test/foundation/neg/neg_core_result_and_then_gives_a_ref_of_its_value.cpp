// The door and_then of an rvalue Result refuses a function whose result can
// borrow a part of the value.
//
// Violation: the function returns a Result of a Ref of a Length, the type of
// the value.  The value ends in and_then, so a Ref of that type could name an
// object that ended.  The Ref names a global Length, so only the type test of
// the door refuses the call.
//
// Expected diagnostic: BorrowsNoPart of foundation/core/Choice.h refuses a
// result that borrows a part of the value.  Thus the call finds no door
// and_then.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {
enum class Code : std::uint8_t {
    closed
};
struct LengthBrand final {};
struct Length {
    using brand_type = LengthBrand;
    int meters = 0;
};
inline Length const fallback_length{};
using Kept = core::Result<core::Ref<Length const, LengthBrand>, Code>;
}  // namespace

int main() {
    Kept const kept = core::Result<Length, Code>{Length{4}}.and_then(
        [](Length /*length*/) noexcept -> Kept { return Kept{core::to(fallback_length)}; });
    return kept.is_ok() ? 0 : 1;
}
