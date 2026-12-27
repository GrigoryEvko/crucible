// The body of the frame door with_view of a SmallList is a const object of a
// named class, and it keeps the View of the frame in a mutable member.  The
// caller reads the member after the call.  The store check of the door
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h) reads the members of
// a const named body in the read_only region, where a mutable member is
// writable, so the store twin of the door refuses the body with its reason.

#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/SmallList.h>

#include <cstddef>

namespace {

struct Keeper {
    mutable ::foundation::core::Option<::foundation::core::View<int const>> kept{::foundation::core::none};
    void operator()(::foundation::core::View<int const> elements) const noexcept {
        kept = ::foundation::core::some(elements);
    }
};

}  // namespace

int main() {
    auto list = ::foundation::core::mint_small_list<int, 2>(
        ::foundation::core::Quantity<::foundation::core::unit::Element, std::size_t>{64});
    Keeper const keeper{};
    list.with_view(keeper);
    return keeper.kept.is_some() ? 0 : 1;
}
