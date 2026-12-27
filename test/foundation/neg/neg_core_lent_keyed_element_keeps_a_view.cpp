// The element door of a keyed holder lends no element that can keep a borrow of a
// local of the body.
//
// Violation: the element holds a View, and the body writes a View of its own
// array through a second name of the element.
//
// Expected diagnostic: the store twin of the door gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Region.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    auto holder = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<Holder, 2>);
    holder.with_element(::foundation::core::index<0>(), [](Holder& held) noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        Holder& second = held;
        second.note = local.view();
    });
    return 0;
}
