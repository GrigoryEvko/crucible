// A body of the read door of one keyed holder writes the View that the door
// lends into a holder of Views of a second class.  The second holder would
// then keep a borrow of the storage of the first one, and a replace of the
// first holder would end that storage under it.  The body stores a borrow
// outside the door, so the store gate of the door refuses it.  A body that
// reaches its own holder is refused by the gate of the key.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

namespace {

struct WordsBrand final {};
struct ViewsBrand final {};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    core::Keyed<core::HeapArray<int>, WordsBrand> words{
        core::mint_heap_array(alloc, core::HeapCount<int>::constant<4>(), 1)};
    core::Keyed<core::HeapArray<core::View<int const>>, ViewsBrand> views{
        core::mint_heap_array(alloc, core::HeapCount<core::View<int const>>::constant<1>(), core::View<int const>{})};
    words.with_view([&views](core::View<int const> run) noexcept { views.write(0, run); });
    words.replace(core::mint_heap_array(alloc, core::HeapCount<int>::constant<4>(), 2));
    return static_cast<int>(views.read(0).expect("the holder holds one View").size());
}
