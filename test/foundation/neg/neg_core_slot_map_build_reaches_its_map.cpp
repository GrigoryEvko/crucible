// A build of insert_with_key that reaches its map does not compile: the build
// runs while its slot has no value, so its gate refuses a build that could
// insert, remove, assign or move the map.

#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

struct HandleTag final {};

int main() {
    auto map = ::foundation::core::mint_slot_map<int, HandleTag>(
        ::foundation::effects::testing::test().alloc,
        ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{4});
    static_cast<void>(map.insert_with_key([&map](auto const /*key*/) noexcept {
        static_cast<void>(map.insert(1));
        return 2;
    }));
    return static_cast<int>(map.size());
}
