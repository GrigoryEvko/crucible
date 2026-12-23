// The right of a place is a proof for one call.  An owner that stored one could
// take storage later with no token at that take, so the copy of a right is
// private, and a member that starts from a parameter does not compile.

#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

namespace {

using Right = ::foundation::core::detail::PlaceRight<::foundation::core::Alloc>;

class KeepsTheRight final {
public:
    explicit KeepsTheRight(Right const& right) noexcept : right_{right} {}

private:
    Right right_;
};

}  // namespace

int main() {
    KeepsTheRight const keeper{::foundation::effects::testing::test().alloc};
    return sizeof(keeper) == 0;
}
