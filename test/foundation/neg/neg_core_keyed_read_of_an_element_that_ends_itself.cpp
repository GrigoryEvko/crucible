// A value read of a keyed holder gives a copy of an element by its bytes.  An
// element with an end of its own does not copy by its bytes, so the holder
// gives it no value read: a caller reads it through with_view or through the
// element door of the holder.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

namespace {

struct ItemsBrand final {};

struct EndsItself {
    int label = 0;
    EndsItself() noexcept = default;
    explicit EndsItself(int given) noexcept : label{given} {}
    EndsItself(EndsItself const&) noexcept = default;
    EndsItself& operator=(EndsItself const&) noexcept = default;
    ~EndsItself() { label = 0; }
};

}  // namespace

int main() {
    core::Keyed<core::HeapArray<EndsItself>, ItemsBrand> items{core::mint_heap_array(
        ::foundation::effects::testing::test().alloc, core::HeapCount<EndsItself>::constant<2>(), EndsItself{3})};
    items.read(1);
    return static_cast<int>(items.size());
}
