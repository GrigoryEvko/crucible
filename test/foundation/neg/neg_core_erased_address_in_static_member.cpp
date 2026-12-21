// A body of the frame of a HeapArray keeps the erased address of an element
// in a member of an object of static storage duration.  The body captures
// nothing, so the store check of the door reads no capture.  An assignment of
// the array after the frame ends the storage of the element, and the restore
// of the kept address then reads freed storage.  An erased address is a
// borrow of its object, so the rule view-escape refuses each static object
// whose type holds one.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace fc = ::foundation::core;

namespace {

[[nodiscard]] ::foundation::effects::Alloc allocation() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

struct KeptHolder {
    fc::ErasedAddress address{};
};

KeptHolder kept_holder{};

}  // namespace

int main() {
    fc::HeapArray<int> run = fc::mint_heap_array(allocation(), fc::HeapCount<int>::constant<8>(), 1);
    run = fc::with_mut(std::move(run), [](auto whole) noexcept {
        auto part = fc::take_window<6>(std::move(whole), 1).expect("the window fits");
        for (int& element : part) {
            kept_holder.address = fc::mint_erased_address(element);
            break;
        }
    });
    // The assignment ends the old storage of the run.  Then the kept address
    // names freed storage.
    run = fc::mint_heap_array(allocation(), fc::HeapCount<int>::constant<8>(), 2);
    return ::foundation::core::detail::restore_erased_<int>(kept_holder.address);
}
