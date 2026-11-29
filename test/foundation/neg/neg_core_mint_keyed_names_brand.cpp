// A caller names the brand of mint_keyed.  Two holders of a brand that the
// caller names would be two holders of one class at two call sites.  The brand
// of a minted holder is the fresh brand of its call, so the pack of the mint
// takes each explicit argument, and the gate of the mint refuses it.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

namespace {

struct HeldBrand final {};

}  // namespace

int main() {
    auto holder = ::foundation::core::mint_keyed<HeldBrand>(::foundation::core::fixed_array_owner<int, 4>);
    holder.with_mut([](auto run) noexcept { static_cast<void>(run.size()); });
    return holder.read(::foundation::core::index<0>());
}
