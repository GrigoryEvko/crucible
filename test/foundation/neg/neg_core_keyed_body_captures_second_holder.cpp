// A body of the element door of a keyed holder captures a second holder of
// the same class.  The two holders are two objects of one type, and the gate
// reads types: it cannot tell the second holder from the first one.  So the
// gate of the key refuses a body that reaches either.  A second holder that the
// body builds as a local of its own compiles, and it opens only its own owner.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {

struct TableBrand final {};
using Table = core::Keyed<core::MaskedArray<std::uint64_t>, TableBrand>;

[[nodiscard]] core::MaskedArray<std::uint64_t> mint_storage() noexcept {
    return core::mint_masked_array<std::uint64_t>(::foundation::effects::testing::test().alloc,
                                                  core::MaskedCount::constant<8>());
}

}  // namespace

int main() {
    Table first{mint_storage()};
    Table second{mint_storage()};
    first.with_masked(0, [&second](std::uint64_t& slot) noexcept {
        second.replace(mint_storage());
        slot = 3;
    });
    return static_cast<int>(first.read_masked(0));
}
