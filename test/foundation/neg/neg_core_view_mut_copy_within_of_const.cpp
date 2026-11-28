// A body asks copy_within to copy elements inside the run of a const ViewMut.
// A const ViewMut writes nothing, so it copies no elements in its run.

#include <foundation/core/Array.h>

int main() {
    using ::foundation::core::CopySource;
    using ::foundation::core::CopyTarget;
    using ::foundation::core::ElementCount;
    auto [array, key] = ::foundation::core::mint_keyed_owner(::foundation::core::fixed_array_owner<int, 4>,
                                                             ::foundation::core::FixedArray<int, 4>{1, 2, 3, 4});
    array.with_mut(key, [](auto out) noexcept {
        auto const& reader = out;
        static_cast<void>(
            copy_within(reader, CopySource{ElementCount{2}}, ElementCount{2}, CopyTarget{ElementCount{0}}));
    });
    return 0;
}
