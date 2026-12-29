// A reborrow lends no element that can keep a borrow of a local of the body.
//
// Violation: the element of the run holds a View.  The body could write a View of its
// own array into each element, and the parent goes on after the call.  The door reads
// only the types, so this body writes an empty View.
//
// Expected diagnostic: the store twin of the reborrow gives the reason.

#include <foundation/core/Region.h>

#include <utility>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
struct RunBrand final {};

[[maybe_unused]] void store_in_a_reborrow(::foundation::core::ViewMut<Holder, RunBrand>&& run) noexcept {
    static_cast<void>(::foundation::core::reborrow(std::move(run), [](auto lent) noexcept {
        for (Holder& held : lent)
            held.note = ::foundation::core::View<int const>{};
    }));
}
}  // namespace

int main() { return 0; }
