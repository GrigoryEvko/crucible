// The body of the element door with_masked of a const MaskedArray keeps a Ref
// of the const element in a variable that it captures by reference.  The Ref
// outlives the door, so a move or an end of the array leaves it on freed
// storage.  The store twin of the door (StoringBody of
// foundation/core/DoorGates.h) refuses the body with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

int main() {
    core::MaskedArray<int> const values =
        core::mint_masked_array<int>(::foundation::effects::testing::test().alloc, core::MaskedCount::constant<4>());
    core::Option<core::Ref<int const>> kept{core::none};
    values.with_masked(std::uint64_t{1},
                       [&kept](int const& value) noexcept { kept = core::some(core::erase_brand(core::to(value))); });
    return kept.is_some() ? 0 : 1;
}
