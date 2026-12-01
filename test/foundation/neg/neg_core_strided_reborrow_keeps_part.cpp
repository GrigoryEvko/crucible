// The body of a reborrow captures an Option of a unique view by reference
// and keeps the lent view in it.  The caller could write the elements through
// the kept view beside the parent that the door gives back.  The lent view has
// the brand of the parent, so the store gate of the frame doors does not read
// the Option as a borrow slot.  The door refuses such a body, and its keep
// twin gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Strided.h>

#include <cstddef>
#include <utility>

int main() {
    auto values = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 6>,
                                                 ::foundation::core::FixedArray<int, 6>{1, 2, 3, 4, 5, 6});
    ::foundation::core::FixedArray<std::size_t, 2> const sizes{2, 3};
    ::foundation::core::FixedArray<std::size_t, 2> const strides{3, 1};
    auto const is_kept = values.with_mut([&](auto run) noexcept -> bool {
        auto unique = ::foundation::core::mint_strided_view_mut(std::move(run), sizes.view(), strides.view(), 0)
                          .expect("a dense matrix has no overlap");
        using Unique = decltype(unique);
        ::foundation::core::Option<Unique> kept{::foundation::core::none};
        unique = ::foundation::core::reborrow(std::move(unique), [&kept](Unique lent) noexcept {
            kept = ::foundation::core::Option<Unique>::some(std::move(lent));
        });
        return kept.is_some() && unique.count() == 6;
    });
    return static_cast<int>(is_kept);
}
