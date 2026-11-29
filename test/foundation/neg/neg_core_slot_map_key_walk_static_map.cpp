// A body with no capture reaches each object of static storage duration, so
// the gate of a walk cannot see a map that a static holds.  The rule
// process-wide-state refuses the static that reaches the state of a map.

#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

struct HandleTag final {};

[[nodiscard]] auto make_map() noexcept {
    return ::foundation::core::mint_slot_map<int, HandleTag>(
        ::foundation::effects::testing::test().alloc,
        ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{4});
}
using Map = decltype(make_map());

[[nodiscard]] Map& shared_map() noexcept {
    static Map map = make_map();
    return map;
}

}  // namespace

int main() {
    static_cast<void>(shared_map().insert(1).expect("the map has a free slot"));
    shared_map().for_each_key([](auto const key) noexcept { static_cast<void>(shared_map().remove(key)); });
    return static_cast<int>(shared_map().size());
}
