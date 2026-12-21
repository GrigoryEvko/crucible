// A function keeps the erased address of the first element that it sees in a
// static local, and gives that element back on each call.  A body of the
// frame of a HeapArray calls it with an element.  After the frame, an
// assignment of the array ends the storage of the element, and the next call
// reads freed storage.  An erased address is a borrow of its object, so the
// rule view-escape refuses the static local that holds it.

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

[[nodiscard]] int read_first_seen(int& element) noexcept {
    static fc::ErasedAddress kept_first = fc::mint_erased_address(element);
    return ::foundation::core::detail::restore_erased_<int>(kept_first);
}

}  // namespace

int main() {
    fc::HeapArray<int> run = fc::mint_heap_array(allocation(), fc::HeapCount<int>::constant<8>(), 1);
    run = fc::with_mut(std::move(run), [](auto whole) noexcept {
        auto part = fc::take_window<6>(std::move(whole), 1).expect("the window fits");
        for (int& element : part) {
            static_cast<void>(read_first_seen(element));
            break;
        }
    });
    // The assignment ends the old storage of the run.  Then the kept address
    // names freed storage.
    run = fc::mint_heap_array(allocation(), fc::HeapCount<int>::constant<8>(), 2);
    int other = 0;
    return read_first_seen(other);
}
