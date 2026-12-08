// The test of is_ok_and lends the value of a Result to its function, as the
// borrow match does.  The function captures the Result by reference and gives
// it a new error, which ends the value that the function reads.  The arm gate
// refuses a function that reaches a writer of a Result of the type of the
// receiver.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

namespace {

enum class Refusal : unsigned char {
    closed = 1
};

using Boxed = core::Result<core::Box<int>, Refusal>;

void replace_result(Boxed& target) noexcept { target = Boxed{core::err(Refusal::closed)}; }

}  // namespace

int main() {
    Boxed held{core::mint_box<int>(::foundation::effects::testing::test().alloc, 77)};
    bool const is_held = held.is_ok_and([&held](core::Box<int> const& box) noexcept {
        replace_result(held);
        return core::with_view(box, [](int const& value) noexcept { return value == 77; });
    });
    return is_held ? 0 : 1;
}
