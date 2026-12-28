// A RefMut names one object, so a move through it is a move of that object.
//
// Violation: an arm of with_mut moves the array of the Option out through its
// RefMut, and it then reads the size of the array through the RefMut.
//
// Expected diagnostic: the borrow check names the read after the move.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Frame.h>

#include <cstddef>
#include <utility>

namespace {
using Items = ::foundation::core::HeapArray<int>;

[[maybe_unused]] std::size_t read_after_a_move(::foundation::core::Option<Items>& held) noexcept {
    return held.with_mut(
        [](auto items) noexcept {
            Items const taken = std::move(*items);
            return items->size() + taken.size();
        },
        []() noexcept { return std::size_t{0}; });
}
}  // namespace

int main() { return 0; }
