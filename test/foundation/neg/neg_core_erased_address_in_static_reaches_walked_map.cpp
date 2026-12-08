// A body of the walk of a SlotMap reaches the holder of the map through an
// erased address in an object of static storage duration.  The body captures
// nothing, so the gate of the walk reads no capture.  The body gives the map a
// new state, which frees the slots of the walk, and then writes the value
// that the walk lends, in freed storage.  An erased address is a borrow of
// its object, so the rule view-escape refuses the static object that holds
// it.

#include <foundation/core/CallRef.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace fc = ::foundation::core;

namespace {

using Capacity = fc::Quantity<fc::unit::Element, std::uint32_t>;
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

struct HandleTag final {};

struct Counted {
    int count = 0;
};

struct Table : Counted {
    struct[[= ::foundation::brand::arena_member_brand{}]] MapTag final {};
    fc::SlotMap<int, HandleTag, MapTag> map;
    explicit Table(Capacity capacity) noexcept
        : map{fc::mint_member_slot_map<int, HandleTag, MapTag>(kAlloc, capacity)} {}
    void refill() noexcept { map = fc::mint_member_slot_map<int, HandleTag, MapTag>(kAlloc, Capacity{4}); }
};

}  // namespace

int main() {
    Table table{Capacity{4}};
    static_cast<void>(table.map.insert(5).expect("a free slot"));
    int total = 0;
    static fc::ErasedAddress kept_table = fc::mint_erased_address(table);
    table.map.for_each_value([](int& value) noexcept {
        ::foundation::core::detail::restore_erased_<Table>(kept_table).refill();
        value += 1;
    });
    table.map.for_each_value([&total](int const& value) noexcept { total += value; });
    return total;
}
