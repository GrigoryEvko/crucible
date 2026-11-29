// A key of a SlotMap comes only from its map.  A word of a key names no map,
// so no constructor builds a key from a word: a caller gives the word to
// admit of the map that it names.

#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

struct HandleTag final {};

int main() {
    auto handles = ::foundation::core::mint_slot_map<int, HandleTag>(
        ::foundation::effects::testing::test().alloc,
        ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{4});
    using Key = decltype(handles)::key_type;
    auto const live = handles.insert(1).expect("the map has a free slot");
    Key const forged{live.word()};
    return handles.get(forged).is_some() ? 1 : 0;
}
