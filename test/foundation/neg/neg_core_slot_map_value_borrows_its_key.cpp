// The key that insert_with_key gives to its build ends with the call.
//
// Violation: the value keeps a Ref of its own key, which is an object of the door.  A value holds a
// copy of its key.
//
// Expected diagnostic: the rule view-escape finds a borrow of an argument of the lent call in its
// result.

#include <foundation/core/Ref.h>
#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {
namespace core = ::foundation::core;

struct Table final {
    struct HandleTag final {};
    struct[[= ::foundation::brand::arena_member_brand{}]] MapTag final {};
    using Key = core::SlotKey<HandleTag, MapTag>;
    struct Value final {
        core::Option<core::Ref<Key const>> own{};
        std::uint64_t payload = 0;
    };
    core::SlotMap<Value, HandleTag, MapTag> map = core::mint_member_slot_map<Value, HandleTag, MapTag>(
        ::foundation::effects::testing::test().alloc, core::Quantity<core::unit::Element, std::uint32_t>{4});
};
}  // namespace

int main() {
    Table table{};
    auto const key = table.map.insert_with_key([](Table::Key const& own) noexcept {
        return Table::Value{.own = core::some(core::erase_brand(core::to(own))), .payload = 5};
    });
    return key.is_ok() ? 0 : 1;
}
