// A keyed holder has no set, no exchange and no update.  A caller writes an
// element through the value write of the holder, write, or in place through
// its element door.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

namespace {

struct WordsBrand final {};

}  // namespace

int main() {
    core::Keyed<core::HeapArray<int>, WordsBrand> words{
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<4>(), 1)};
    words.set(2, 3);
    return static_cast<int>(words.size());
}
