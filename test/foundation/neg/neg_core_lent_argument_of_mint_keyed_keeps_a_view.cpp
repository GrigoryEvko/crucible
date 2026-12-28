// The mint of a holder Keyed forwards no argument that can keep a borrow of a local
// of the maker.
//
// Violation: the argument is an object of the caller that holds a View.  The maker
// writes a View of its own array through a second name of the argument, and then it
// gives the owner.
//
// Expected diagnostic: HeldOwnerMake of foundation/core/Keyed.h refuses the maker,
// and it names LentArgument of foundation/core/CaptureStore.h.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Region.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    Holder outer{};
    auto const kept = ::foundation::core::mint_keyed(
        [](::foundation::core::MintedBrand<::foundation::core::Unkeyed>, Holder& other) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            Holder& second = other;
            second.note = local.view();
            return ::foundation::core::FixedArray<int, 2>{};
        },
        outer);
    return static_cast<int>(kept.size() + outer.note.size());
}
