// A body of the element door of a keyed holder of a FixedHeapArray captures
// an ErasedAddress.  The address is the address of a closure that reaches the
// holder.  The body gives the closure back with restore, and its call opens a
// second door of the holder under the element that the first door lends.  The
// gate of the key reads no class behind the address.  The gate of an erased
// object refuses the body.

#include <foundation/core/CallRef.h>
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
    auto reopen = [&words]() noexcept { words.with_element(core::index<0>(), [](int& again) noexcept { again = 2; }); };
    core::ErasedAddress const hidden = core::mint_erased_address(reopen);
    words.with_element(core::index<0>(), [hidden](int& element) noexcept {
        ::foundation::core::detail::restore_erased_<decltype(reopen)>(hidden)();
        element = 1;
    });
    return words.read(core::index<0>());
}
