// An argument of the value door build_at of a FixedArray is a reference to a
// class that holds the owner of the array by value, two classes deep.  The
// function reads the element that the door builds through that reference,
// while the new element takes its storage.  The walk of the door reads each
// part that the referent holds by value, at each depth, so it finds the array.

#include <foundation/core/Array.h>
#include <foundation/core/Index.h>

namespace {

struct Slot {
    int value = 0;
    int twice = 0;
};

struct SlotOwner {
    ::foundation::core::FixedArray<Slot, 4> slots{};
};

struct DeepOwner {
    SlotOwner owner{};
};

}  // namespace

int main() {
    DeepOwner deep{};
    deep.owner.slots.build_at(
        ::foundation::core::index<0>(),
        [](DeepOwner const& given) noexcept {
            return Slot{.value = given.owner.slots.at(::foundation::core::index<0>()).twice, .twice = 0};
        },
        deep);
    return deep.owner.slots.at(::foundation::core::index<0>()).value;
}
