// A body of the frame of a HeapArray keeps the erased address of an element
// in an Option of static storage duration.  The body captures nothing, so the
// store check of the door reads no capture.  An assignment of the array after
// the frame ends the storage of the element, and the restore of the kept
// address then reads freed storage.  An erased address is a borrow of its
// object, so the rule view-escape refuses each static object whose type holds
// one, also as the payload of a sum.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace fc = ::foundation::core;

namespace {

[[nodiscard]] ::foundation::effects::Alloc allocation() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

fc::Option<fc::ErasedAddress> kept_option{};

}  // namespace

int main() {
    fc::HeapArray<int> run = fc::mint_heap_array(allocation(), fc::HeapCount<int>::constant<8>(), 1);
    run = fc::with_mut(std::move(run), [](auto whole) noexcept {
        auto part = fc::take_window<6>(std::move(whole), 1).expect("the window fits");
        for (int& element : part) {
            kept_option = fc::some(fc::mint_erased_address(element));
            break;
        }
    });
    // The assignment ends the old storage of the run.  Then the kept address
    // names freed storage.
    run = fc::mint_heap_array(allocation(), fc::HeapCount<int>::constant<8>(), 2);
    fc::Option<fc::ErasedAddress> taken = kept_option;
    return ::foundation::core::detail::restore_erased_<int>(std::move(taken).expect("the body kept an address"));
}
