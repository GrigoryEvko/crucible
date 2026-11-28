// A body moves its ViewMut into copy_within.  The door borrows the writer for
// the call and gives no ViewMut back, so a moved ViewMut would end with the
// call, and the body would lose the writer of its run.

#include <foundation/core/Array.h>

#include <utility>

int main() {
    using ::foundation::core::CopySource;
    using ::foundation::core::CopyTarget;
    using ::foundation::core::ElementCount;
    auto [array, key] = ::foundation::core::mint_keyed_owner(::foundation::core::fixed_array_owner<int, 4>,
                                                             ::foundation::core::FixedArray<int, 4>{1, 2, 3, 4});
    array.with_mut(key, [](auto out) noexcept {
        static_cast<void>(
            copy_within(std::move(out), CopySource{ElementCount{2}}, ElementCount{2}, CopyTarget{ElementCount{0}}));
    });
    return 0;
}
