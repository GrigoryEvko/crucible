// Tier 4 refuses two atoms on Lifetime.  Lifetime is a Lattice axis in the
// table of fixy/Axis.h, so it carries one grade, and the pack does not say
// which of the two lives the value is good for.

#include <fixy/Core.h>
#include <fixy/Fn.h>
#include <foundation/Brand.h>

namespace neg_fn_tier4_pair_on_lifetime_types {
struct[[= ::foundation::brand::arena_family_brand{}]] BufferTag final {};
}  // namespace neg_fn_tier4_pair_on_lifetime_types

int main() {
    [[maybe_unused]] ::fixy::fn<int, ::fixy::atom::within<neg_fn_tier4_pair_on_lifetime_types::BufferTag>,
                                ::fixy::atom::within<::fixy::StaticStorageBrand>> refused{};
    return 0;
}
