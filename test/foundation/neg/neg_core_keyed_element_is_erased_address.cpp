// The element of a keyed holder is an ErasedAddress.  Each element holds the
// address of a closure that reaches the holder.  A body of a door that captures
// nothing could give the closure back from the element, and its call would give
// the holder new storage under that element.  A holder refuses an element type
// that reaches an erased object.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

namespace {

struct TableBrand final {};

[[nodiscard]] core::MaskedArray<core::ErasedAddress> mint_storage() noexcept {
    return core::mint_masked_array<core::ErasedAddress>(::foundation::effects::testing::test().alloc,
                                                        core::MaskedCount::constant<8>());
}

}  // namespace

int main() {
    core::Keyed<core::MaskedArray<core::ErasedAddress>, TableBrand> table{mint_storage()};
    auto reopen = [&table]() noexcept { table.replace(mint_storage()); };
    table.fill(core::mint_erased_address(reopen));
    return static_cast<int>(table.size());
}
