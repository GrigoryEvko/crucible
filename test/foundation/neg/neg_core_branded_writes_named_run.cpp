// A scope takes the unique borrow of its run by move.  A named ViewMut that
// stays with the caller would be a second writer of the run while the scope
// lasts.

#include <foundation/core/Branded.h>
#include <foundation/core/Keyed.h>

int main() {
    auto storage = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>,
                                                  ::foundation::core::FixedArray<int, 4>{1, 2, 3, 4});
    return storage.with_mut([](auto run) noexcept -> int {
        return ::foundation::core::mint_branded_scope(
            run, [](auto& writer) noexcept { return static_cast<int>(writer.size()); });
    });
}
