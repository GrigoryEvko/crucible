// The element of a keyed holder is an ErasedAddress.  Each element holds the
// address of a closure that reaches the holder.  The body of the element door
// captures nothing, so the gates of the body read nothing.  The body gives the
// closure back from the element that the door lends, and its call gives the
// holder new storage under that element.  A holder refuses an element type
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
    table.with_masked(3, [](core::ErasedAddress& slot) noexcept {
        ::foundation::core::detail::restore_erased_<decltype(reopen)>(slot)();
        slot = core::ErasedAddress{};
    });
    return static_cast<int>(table.size());
}
