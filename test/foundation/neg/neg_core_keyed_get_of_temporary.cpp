// get of a keyed holder of a HeapArray gives a Ref into the storage of the
// holder.  A temporary holder ends at the end of the full expression, so get of
// an rvalue holder does not compile.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {

struct WordsBrand final {};
using Words = core::Keyed<core::HeapArray<std::uint64_t>, WordsBrand>;

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    auto dangling = Words{core::mint_heap_array(alloc, 4, std::uint64_t{1})}.get(0);
    static_cast<void>(dangling);
    return 0;
}
