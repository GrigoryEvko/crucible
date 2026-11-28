// An arm of a keyed element door captures an ErasedAddress.  The address is the
// address of a closure that reaches the holder and its key.  The arm gives the
// closure back with restore, and its call gives the holder new storage under
// the element that the door lends.  The gate of the key reads no class behind
// the address.  The gate of an erased object refuses the arm.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/KeyedArray.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    auto [words, key] = core::mint_keyed_owner(core::keyed_heap_array_owner<std::uint32_t>,
                                               core::mint_heap_array(alloc, 8, std::uint32_t{0}));
    auto reopen = [&words, &key, alloc]() noexcept {
        words.replace(key, core::mint_heap_array(alloc, 16, std::uint32_t{0}));
    };
    core::ErasedAddress const hidden = core::mint_erased_address(reopen);
    words.with_element(
        key, 3,
        [hidden](std::uint32_t& slot) noexcept {
            hidden.restore<decltype(reopen)>()();
            slot = 1;
        },
        [] noexcept {});
    return static_cast<int>(words.size());
}
