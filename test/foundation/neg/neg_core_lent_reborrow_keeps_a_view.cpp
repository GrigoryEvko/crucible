// A reborrow lends no element that can keep a borrow of a local of the body.
//
// Violation: the element of the run holds a View.  The body writes a View of its
// own array into each element, and the parent goes on after the call.
//
// Expected diagnostic: the store twin of the reborrow gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <utility>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
struct RunBrand final {};

[[maybe_unused]] void store_in_a_reborrow(::foundation::core::ViewMut<Holder, RunBrand>&& run) noexcept {
    static_cast<void>(::foundation::core::reborrow(std::move(run), [](auto lent) noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        for (Holder& held : lent)
            held.note = local.view();
    }));
}
}  // namespace

int main() { return 0; }
