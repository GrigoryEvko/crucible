// A body of the element door of a keyed holder gives a View of the storage of
// its element out of the call, as a read door of an array gives a borrow of an
// element.  A later door of the holder can end the element, and the View would
// then name freed storage.  No door of a holder gives a borrow out of a call:
// the result of a body holds no borrow, so the door has no match for the body.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

namespace core = ::foundation::core;

namespace {

struct Slot {
    core::HeapArray<int> items{};
};

}  // namespace

int main() {
    auto holder = core::mint_keyed(core::fixed_array_owner<Slot, 2>);
    auto const view = holder.with_element(core::index<0>(), [](Slot& slot) noexcept { return slot.items.view(); });
    return static_cast<int>(view.size());
}
