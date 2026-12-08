// An arm of a borrow match captures by copy a Ref of the Option that the match
// reads, and it clears the Option through the Ref.  A capture by copy of a
// borrow still names the Option, so the arm gate refuses the arm.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace core = ::foundation::core;

int main() {
    core::Option<int> held = core::Option<int>::some(5);
    auto const other = core::to(held);
    return held.match(
        [other](int const& value) noexcept {
            *other = core::none;
            return value;
        },
        [] noexcept { return 0; });
}
