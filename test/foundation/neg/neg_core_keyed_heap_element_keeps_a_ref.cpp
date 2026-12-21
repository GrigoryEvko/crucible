// An arm of the element door of a keyed holder of a HeapArray keeps a Ref of
// its element in a variable that it captures by reference.  A later door of
// the holder can give the array new storage, and the Ref would then name freed
// storage.  The store twin of the door (StoringBody of
// foundation/core/DoorGates.h) refuses the arms with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {
struct WordsBrand final {};
}  // namespace

int main() {
    core::Keyed<core::HeapArray<std::uint64_t>, WordsBrand> words{core::mint_heap_array(
        ::foundation::effects::testing::test().alloc, core::HeapCount<std::uint64_t>::constant<4>(), std::uint64_t{0})};
    core::Option<core::Ref<std::uint64_t>> kept{core::none};
    words.with_element(
        1, [&kept](std::uint64_t& word) noexcept { kept = core::some(core::erase_brand(core::to(word))); },
        [] noexcept {});
    return kept.is_some() ? 0 : 1;
}
