// The mint of a holder Keyed forwards no argument that can keep a borrow of a local
// of the maker.
//
// Violation: the argument is an object of the caller that holds a View.  The maker
// could leave a View of its own array there before it gives the owner.  The mint
// reads only the types, so this maker writes nothing.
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
    auto const kept =
        ::foundation::core::mint_keyed([](::foundation::core::MintedBrand<::foundation::core::Unkeyed>,
                                          Holder&) noexcept { return ::foundation::core::FixedArray<int, 2>{}; },
                                       outer);
    return static_cast<int>(kept.size() + outer.note.size());
}
