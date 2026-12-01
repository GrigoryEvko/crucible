// The body of a reborrow splits the lent view and gives a part back.  The
// part names the brand of the frame, so it would be a writer of the elements
// beside the parent that the door gives back.  The door refuses the result,
// and its result twin gives the reason.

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
        auto [part, back] = ::foundation::core::reborrow(std::move(unique), [](auto lent) noexcept {
            auto [head, tail] =
                ::foundation::core::split_at(std::move(lent), ::foundation::core::index<0>(), 1).expect("it fits");
            static_cast<void>(tail.count());
            return std::move(head);
        });
        return part.count() + back.count();
    });
    return static_cast<int>(count);
}
