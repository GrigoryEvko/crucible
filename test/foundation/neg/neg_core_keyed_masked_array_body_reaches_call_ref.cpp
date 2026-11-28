// A body of a keyed element door captures a CallRef.  The CallRef hides a
// closure that reaches the holder and its key, so the call gives the holder
// new storage under the element that the door lends.  The gate of the key
// reads no class behind the CallRef.  The gate of an erased object refuses the
// body.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/KeyedArray.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    auto [table, key] = core::mint_keyed_owner(core::keyed_masked_array_owner<std::uint32_t>,
                                               core::mint_masked_array<std::uint32_t>(alloc, 8));
    auto reopen = [&table, &key, alloc]() noexcept {
        table.replace(key, core::mint_masked_array<std::uint32_t>(alloc, 16));
    };
    core::CallRef<void() noexcept> const hidden{reopen};
    table.with_masked(key, 3, [&hidden](std::uint32_t& slot) noexcept {
        hidden();
        slot = 1;
    });
    return static_cast<int>(table.at_masked(3));
}
