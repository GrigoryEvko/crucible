// The read door of a keyed holder of a HeapArray lends the View of the storage
// of the holder to a body.  A temporary holder ends at the end of the full
// expression, so the read door of an rvalue holder does not compile.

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
    Words{core::mint_heap_array(alloc, core::HeapCount<std::uint64_t>::constant<4>(), std::uint64_t{1})}.with_view(
        [](core::View<std::uint64_t const> run) noexcept { return run.size(); });
    return 0;
}
