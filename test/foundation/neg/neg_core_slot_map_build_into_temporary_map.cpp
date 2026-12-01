// An insert_with_key into a temporary map does not compile: the key would name
// a map that the full expression ends.

#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

struct HandleTag final {};

int main() {
    auto const key = ::foundation::core::mint_slot_map<int, HandleTag>(
                         ::foundation::effects::testing::test().alloc,
                         ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{4})
                         .insert_with_key([](auto const /*key*/) noexcept { return 1; });
    return static_cast<int>(sizeof(key));
}
