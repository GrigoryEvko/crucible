// mint_keyed takes a maker that gives only a keyed owner: its call takes the
// proof of a key brand, and no proof of Unkeyed.  A holder holds an owner with
// no key beside its own key, so such a maker builds no owner of a holder, and
// the mint has no match for it.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/KeyedMint.h>

namespace core = ::foundation::core;

namespace {

struct KeyedArrayOwner final {
    template <core::IsKeyBrand Brand>
    [[nodiscard]] constexpr core::FixedArray<int, 4, Brand>
    operator()(core::MintedBrand<Brand> /*proof*/) const noexcept {
        return core::FixedArray<int, 4, Brand>{};
    }
};

}  // namespace

int main() {
    auto holder = core::mint_keyed(KeyedArrayOwner{});
    return holder.read(core::index<0>());
}
