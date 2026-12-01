// split_at consumes the one writer of a unique strided view and gives the
// writers of its two parts.  A named unique view stays with its holder, so
// the holder would keep a second writer of each element of the parts.  The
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
        auto [head, tail] = ::foundation::core::split_at(unique, ::foundation::core::index<0>(), 1).expect("it fits");
        return head.count() + tail.count();
    });
    return static_cast<int>(count);
}
