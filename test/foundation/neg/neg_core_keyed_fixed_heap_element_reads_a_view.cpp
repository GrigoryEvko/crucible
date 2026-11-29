// The body of the element door of a keyed holder of a FixedHeapArray captures
// a View of the same holder.  The door gives the element to the body by a
// reference, so a read of the View aliases the write of the element.  The door
// reads the run of the array that the holder holds, so the kind stale-borrow of
// the rule view-escape reads the lend as a borrow of the holder and refuses the
// call.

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
    return words.with_element(core::index<0>(), [elements](int& element) noexcept {
        element = 7;
        return elements.at(core::index<0>());
    });
}
