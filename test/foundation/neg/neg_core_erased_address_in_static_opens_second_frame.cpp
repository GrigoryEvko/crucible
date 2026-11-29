// A body of the frame of a keyed FixedArray opens a second frame of the same
// array.  It reaches the array and its key through an erased address in an
// object of static storage duration, so it captures nothing, and the gate of
// the key reads no capture.  The two frames lend two ViewMuts of two brands
// over the same storage, against the alias proof of foundation/core/Frame.h,
// and the copy of two brands takes its memcpy over the overlap.  An erased
// address is a borrow of its object, so the rule view-escape refuses the
// static object that holds it.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Region.h>

#include <utility>

namespace fc = ::foundation::core;

namespace {

template <class Array, class Key>
struct Holder {
    Array& array;
    Key& key;
};

fc::ErasedAddress kept_holder{};

}  // namespace

int main() {
    auto [array, key] = fc::mint_keyed_owner(fc::fixed_array_owner<int, 64>);
    using HolderOf = Holder<decltype(array), decltype(key)>;
    HolderOf holder{array, key};
    kept_holder = fc::mint_erased_address(holder);
    array.with_mut(key, [](auto outer) noexcept {
        HolderOf& reached = kept_holder.restore<HolderOf>();
        auto outer_part = fc::take_window<63>(std::move(outer), 0).expect("the window fits");
        reached.array.with_mut(reached.key, [&outer_part](auto inner) noexcept {
            auto inner_part = fc::take_window<63>(std::move(inner), 1).expect("the window fits");
            fc::copy(std::move(inner_part), outer_part).expect("one count");
        });
    });
    return 0;
}
