// The mint of a holder of its own key forwards no argument that can keep a borrow of
// a local of the maker.
//
// Violation: the argument is an object of the caller that holds a View.  The maker of
// a ring writes a View of its own array through a second name of the argument, and
// then it gives the ring.
//
// Expected diagnostic: OwnHolderMake of foundation/core/KeyedMint.h refuses the
// maker, and it names LentArgument of foundation/core/CaptureStore.h.

#include <fixy/CyclicBuffer.h>
#include <foundation/core/Array.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/core/Region.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};

struct RingMaker {
    template <class Brand>
        requires(!std::same_as<Brand, ::foundation::core::Unkeyed>)
    [[nodiscard]] auto operator()(::foundation::core::MintedBrand<Brand> proof, Holder& other) const noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        Holder& second = other;
        second.note = local.view();
        return ::fixy::cyclic_buffer_owner<int, 4>(proof);
    }
};
}  // namespace

int main() {
    Holder outer{};
    auto const ring = ::foundation::core::mint_keyed(RingMaker{}, outer);
    return static_cast<int>(ring.size() + outer.note.size());
}
