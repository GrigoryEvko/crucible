// A keyed holder has no value door: no set, no exchange and no update.  A
// caller writes an element in place through the element door of the holder.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

namespace {

struct WordsBrand final {};

}  // namespace

int main() {
    core::Keyed<core::HeapArray<int>, WordsBrand> words{
        core::mint_heap_array(::foundation::effects::testing::test().alloc, 4, 1)};
    words.set(2, 3);
    return static_cast<int>(words.size());
}
