// The body of a reborrow of a ViewMut captures an Option of the ViewMut type
// by reference and keeps the lent ViewMut in it.  The caller could write the
// run through the kept ViewMut beside the parent that the door gives back.
// The lent ViewMut has the brand of the parent, so the store gate of the
// frame doors does not read the Option as a borrow slot.  The door refuses
// such a body, and its keep twin gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Region.h>

#include <utility>

int main() {
    auto values = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 6>,
                                                 ::foundation::core::FixedArray<int, 6>{1, 2, 3, 4, 5, 6});
    bool const is_kept = values.with_mut([](auto run) noexcept -> bool {
        using Run = decltype(run);
        ::foundation::core::Option<Run> kept{::foundation::core::none};
        run = ::foundation::core::reborrow(std::move(run), [&kept](Run lent) noexcept {
            kept = ::foundation::core::Option<Run>::some(std::move(lent));
        });
        return kept.is_some() && run.size() == 6;
    });
    return static_cast<int>(is_kept);
}
