// The body of the frame door of a keyed holder of a FixedHeapArray reads a
// View of the same holder.  The door lends the run to the body under a unique
// borrow, so a read of the View would read under the writes of the body.  A
// View of a holder lives only in a body of its read door, and that body
// reaches no door of its holder: the gate of the read door refuses the nest,
// with no rule of the plugin.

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
    return words.with_view([&words](core::View<int const, 4> elements) noexcept {
        return words.with_mut([elements](auto run) noexcept {
            for (int& element : run) {
                element = 7;
            }
            return elements.at(core::index<0>());
        });
    });
}
