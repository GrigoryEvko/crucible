// A reborrow lends its body the one writer of the elements of a unique
// strided view, while its frame holds the parent.  A named unique view stays
// with its holder, so the view of the body would be a second writer.  The
// door takes only an rvalue.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Strided.h>

#include <cstddef>
#include <utility>

int main() {
    auto values = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 6>,
                                                 ::foundation::core::FixedArray<int, 6>{1, 2, 3, 4, 5, 6});
    ::foundation::core::FixedArray<std::size_t, 2> const sizes{2, 3};
    ::foundation::core::FixedArray<std::size_t, 2> const strides{3, 1};
    auto const count = values.with_mut([&](auto run) noexcept -> std::size_t {
        auto unique = ::foundation::core::mint_strided_view_mut(std::move(run), sizes.view(), strides.view(), 0)
                          .expect("a dense matrix has no overlap");
        unique = ::foundation::core::reborrow(unique, [](auto lent) noexcept { static_cast<void>(lent.count()); });
        return unique.count();
    });
    return static_cast<int>(count);
}
