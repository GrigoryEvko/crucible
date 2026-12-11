// The key of a computation that peers share reads the stable_number of its
// function and no name, so a function with no number has no key that
// survives a rename, and the key stops the build with the name of the
// function and the family.

#include <crucible/cipher/ComputationCacheFederation.h>
#include <foundation/effects/Row.h>

#include <cstddef>

namespace neg_computation_cache_federation_unnumbered_function_types {
inline void unnumbered(int) noexcept {}
}  // namespace neg_computation_cache_federation_unnumbered_function_types

namespace eff = ::foundation::effects;
using neg_computation_cache_federation_unnumbered_function_types::unnumbered;

int main() {
    constexpr ::foundation::core::FixedArray<std::byte, 32> key_bytes{};
    const ::crucible::cipher::federation::FederationHashKey hash_key{key_bytes.view()};
    (void)::crucible::cipher::federation::federation_key<&unnumbered, eff::Row<>, int>(hash_key);
    return 0;
}
