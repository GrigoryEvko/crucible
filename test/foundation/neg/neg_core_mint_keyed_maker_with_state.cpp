// A maker holds a value of its own.  The mint takes each input of the owner
// through its list of arguments, so the call site shows what the owner holds.
// A maker with state would hide an input, so the gate of the mint of a holder
// refuses each maker that is not empty.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

namespace {

struct FilledArrayOwner final {
    int fill = 0;

    template <class Brand>
    [[nodiscard]] constexpr ::foundation::core::FixedArray<int, 4>
    operator()(::foundation::core::MintedBrand<Brand> /*proof*/) const noexcept {
        return ::foundation::core::FixedArray<int, 4>{fill, fill, fill, fill};
    }
};

}  // namespace

int main() {
    auto holder = ::foundation::core::mint_keyed(FilledArrayOwner{7});
    return holder.read(::foundation::core::index<0>());
}
