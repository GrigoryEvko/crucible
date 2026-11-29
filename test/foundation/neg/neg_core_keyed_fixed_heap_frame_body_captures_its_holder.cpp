// A body of the frame door of a keyed holder of a FixedHeapArray captures its
// holder and opens a second frame of it.  The second frame would give a second
// ViewMut over the run of the first one.  A holder holds its key, so the gate
// of the key refuses a body that reaches the holder.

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
    words.with_mut([&words](auto run) noexcept {
        words.with_mut([](auto again) noexcept {
            for (int& element : again) {
                element = 2;
            }
        });
        for (int& element : run) {
            element = 1;
        }
    });
    return words.read(core::index<0>());
}
