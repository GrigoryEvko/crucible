// The walk of the values of a map whose value reaches the map does not
// compile: a body could change the map through the value that it gets.  The
// value holds a Ref of the class that holds the map.

#include <foundation/Brand.h>
#include <foundation/core/Ref.h>
#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

struct HandleTag final {};

template <class Tag>
struct Table;
template <class Tag>
struct TableBrand final {};

template <class Tag>
struct Entry final {
    ::foundation::core::Ref<Table<Tag>, TableBrand<Tag>> table;
};

template <class Tag>
struct Table final {
    struct[[= ::foundation::brand::arena_member_brand{}]] MapTag final {};
    ::foundation::core::SlotMap<Entry<Tag>, HandleTag, MapTag> map =
        ::foundation::core::mint_member_slot_map<Entry<Tag>, HandleTag, MapTag>(
            ::foundation::effects::testing::test().alloc,
            ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{4});
};

struct TableTag final {};

int main() {
    Table<TableTag> table{};
    table.map.for_each_value([](Entry<TableTag> const& entry) noexcept { static_cast<void>(entry); });
    return static_cast<int>(table.map.size());
}
