// The body of the frame door of a keyed holder of a FixedHeapArray captures a
// View of the same holder.  The door lends the run to the body under a unique
// borrow, so a read of the View reads under the writes of the body.  The kind
// stale-borrow of the rule view-escape refuses the call.

#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

namespace {

struct WordsBrand final {};

}  // namespace

int main() {
    core::Keyed<core::FixedHeapArray<int, 4>, WordsBrand> words{core::fixed_heap_array_owner<int, 4>,
                                                                ::foundation::effects::testing::test().alloc, 0};
    core::View<int const, 4> const elements = words.view();
    return words.with_mut([elements](auto run) noexcept {
        for (int& element : run) {
            element = 7;
        }
        return elements.at(core::index<0>());
    });
}
