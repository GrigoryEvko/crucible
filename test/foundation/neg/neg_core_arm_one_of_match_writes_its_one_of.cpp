// An arm of the borrow match of a OneOf captures the OneOf by reference and
// gives it a new alternative, which ends the Box that the arm reads.  The arm
// gate of the match refuses an arm that reaches a writer of a OneOf of the
// type of the receiver.

#include <foundation/core/OneOf.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

namespace {

enum class Refusal : unsigned char {
    full = 1
};

using Reading = core::OneOf<core::Box<int>, Refusal>;

void replace_reading(Reading& target) noexcept { target = Reading{Refusal::full}; }

}  // namespace

int main() {
    Reading held{core::mint_box<int>(::foundation::effects::testing::test().alloc, 81)};
    return held.match(
        [&held](core::Box<int> const& box) noexcept {
            replace_reading(held);
            return core::with_view(box, [](int const& value) noexcept { return value; });
        },
        [](Refusal const&) noexcept { return 0; });
}
