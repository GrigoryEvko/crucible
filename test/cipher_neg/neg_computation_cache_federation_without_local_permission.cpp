#include <crucible/cipher/ComputationCacheFederation.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Row.h>

#include <cstddef>

namespace eff = ::foundation::effects;

inline void neg_payload(int) noexcept {}

int main() {
    constexpr ::foundation::core::FixedArray<std::byte, 32> key_bytes{};
    const ::crucible::cipher::federation::FederationHashKey hash_key{key_bytes.view()};
    auto buf = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::byte, 64>);
    buf.with_mut([&hash_key](auto run) noexcept {
        auto written =
            ::crucible::cipher::federation::serialize_computation_cache_federation_entry<&neg_payload, eff::Row<>, int>(
                hash_key, std::move(run), ::fixy::View<std::byte const>{});
        (void)written;
    });
    return 0;
}
