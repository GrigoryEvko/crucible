// A body moves its ViewMut into swap_at.  The door borrows the writer for the
// call and gives nothing back, so a moved ViewMut would end with the call, and
// the body would lose the writer of its run.

#include <foundation/core/Array.h>

#include <utility>

int main() {
    auto [array, key] = ::foundation::core::mint_keyed_owner(::foundation::core::fixed_array_owner<int, 4>,
                                                             ::foundation::core::FixedArray<int, 4>{1, 2, 3, 4});
    array.with_mut(key, [](auto out) noexcept {
        swap_at(std::move(out), ::foundation::core::index<0>(), ::foundation::core::index<3>());
    });
    return 0;
}
