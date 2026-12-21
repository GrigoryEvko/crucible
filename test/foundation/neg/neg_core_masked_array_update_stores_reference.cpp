// The body of update_masked of a MaskedArray gets a copy of the element that
// ends with the call, and it keeps a Ref of the copy in a variable that it
// captures by reference.  The Ref names the frame of the door after the call.
// The store twin of the door (StoringBody of foundation/core/DoorGates.h)
// refuses the body with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

int main() {
    core::MaskedArray<int> values =
        core::mint_masked_array<int>(::foundation::effects::testing::test().alloc, core::MaskedCount::constant<4>());
    core::Option<core::Ref<int>> kept{core::none};
    values.update_masked(std::uint64_t{1},
                         [&kept](int& value) noexcept { kept = core::some(core::erase_brand(core::to(value))); });
    return kept.is_some() ? 0 : 1;
}
