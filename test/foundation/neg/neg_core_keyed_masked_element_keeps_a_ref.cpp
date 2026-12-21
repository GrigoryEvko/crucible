// A body of the element door with_masked of a keyed holder of a MaskedArray
// keeps a Ref of its element in a variable that it captures by reference.  A
// later door of the holder can end the element, and the Ref would then name
// freed storage.  The store twin of the door (StoringBody of
// foundation/core/DoorGates.h) refuses the body with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {
struct TableBrand final {};
}  // namespace

int main() {
    core::Keyed<core::MaskedArray<std::uint64_t>, TableBrand> table{core::mint_masked_array<std::uint64_t>(
        ::foundation::effects::testing::test().alloc, core::MaskedCount::constant<4>())};
    core::Option<core::Ref<std::uint64_t>> kept{core::none};
    table.with_masked(3,
                      [&kept](std::uint64_t& word) noexcept { kept = core::some(core::erase_brand(core::to(word))); });
    return kept.is_some() ? 0 : 1;
}
