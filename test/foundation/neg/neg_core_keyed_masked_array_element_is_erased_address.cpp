// The element of a keyed holder is an ErasedAddress.  Each element holds the
// address of a closure that reaches the holder and its key.  The body of the
// element door captures nothing, so the gates of the body read nothing.  The
// body gives the closure back from the element that the door lends, and its
// call gives the holder new storage under that element.  A holder refuses an
// element type that reaches an erased object.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/KeyedArray.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

namespace {

// Each element of the table takes the address.  The address comes in as a
// parameter, so this call names the table and the key alone.
template <class Table, class Key>
void fill_each(Table& table, Key& key, core::ErasedAddress address) noexcept {
    table.fill(key, address);
}

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    auto [table, key] = core::mint_keyed_owner(core::keyed_masked_array_owner<core::ErasedAddress>,
                                               core::mint_masked_array<core::ErasedAddress>(alloc, 8));
    auto reopen = [&table, &key, alloc]() noexcept {
        table.replace(key, core::mint_masked_array<core::ErasedAddress>(alloc, 16));
    };
    fill_each(table, key, core::mint_erased_address(reopen));
    table.with_masked(key, 3, [](core::ErasedAddress& slot) noexcept {
        slot.restore<decltype(reopen)>()();
        slot = core::ErasedAddress{};
    });
    return static_cast<int>(table.size());
}
