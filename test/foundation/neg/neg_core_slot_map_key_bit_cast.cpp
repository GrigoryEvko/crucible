// A key of a SlotMap, built from the bytes of two words with the bit cast of
// the Scalar family.  Such a key names a slot that its map never gave.  A
// key holds a byte seal, and the walk of the Scalar family refuses a class
// with a seal.  So the key is not bit valid, and the bit cast has no
// candidate.

#include <foundation/core/Scalar.h>
#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

struct HandleTag final {};

struct TwoWords final {
    std::uint64_t identity = 1;
    std::uint64_t word = std::uint64_t{1} << 32;
};

int main() {
    auto handles = ::foundation::core::mint_slot_map<int, HandleTag>(
        ::foundation::effects::testing::test().alloc,
        ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{4});
    using Key = decltype(handles)::key_type;
    static_cast<void>(handles.insert(1).expect("the map has a free slot"));
    auto const forged = ::foundation::core::bit_cast<Key>(TwoWords{});
    return handles.get(forged).is_some() ? 1 : 0;
}
