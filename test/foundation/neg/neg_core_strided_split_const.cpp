// A const reference to a unique strided view reads its elements, and it
// writes none of them.  split_at gives the writers of the two parts, so the
// door refuses a const unique view, also through std::move.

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
        auto const unique = ::foundation::core::mint_strided_view_mut(std::move(run), sizes.view(), strides.view(), 0)
                                .expect("a dense matrix has no overlap");
        auto [head, tail] =
            ::foundation::core::split_at(std::move(unique), ::foundation::core::index<0>(), 1).expect("it fits");
        return head.count() + tail.count();
    });
    return static_cast<int>(count);
}
