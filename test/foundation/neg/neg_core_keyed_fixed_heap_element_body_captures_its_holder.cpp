// A body of the element door of a keyed holder of a FixedHeapArray captures
// its holder by a reference to const and reads it.  A body that reaches the
// holder could open a second door of it, and that door would give a second
// reference to the element.  A holder holds its key, so the gate of the key
// refuses the body.

#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

namespace {

struct WordsBrand final {};
using Words = core::Keyed<core::FixedHeapArray<int, 4>, WordsBrand>;

}  // namespace

int main() {
    Words words{core::fixed_heap_array_owner<int, 4>, ::foundation::effects::testing::test().alloc, 0};
    Words const& same = words;
    words.with_element(core::index<0>(), [&same](int& element) noexcept { element = static_cast<int>(same.size()); });
    return words.read(core::index<0>());
}
