// The compile-time checks of foundation/core/MustBeGiven.h.

#include <foundation/core/MustBeGiven.h>

#include <type_traits>

namespace foundation::core::must_be_given_checks {

// A field that each builder gives, beside one with a first value.
template <class Mark>
struct Frame {
    unsigned cell = must_be_given<Mark, unsigned>();
    int count = 0;
};

// The class stays an aggregate that code copies and assigns, and it has no object
// with no cell.
static_assert(std::is_aggregate_v<Frame<int>> && std::is_trivially_copyable_v<Frame<int>>);
static_assert(std::is_copy_assignable_v<Frame<int>> && !std::is_default_constructible_v<Frame<int>>);

// A builder that gives the cell takes the first value of the count.
[[nodiscard]] consteval bool keeps_the_given_cell() noexcept {
    Frame<int> frame{7};
    Frame<int> const other{7, 3};
    frame = other;
    return frame.cell == 7 && frame.count == 3;
}
static_assert(keeps_the_given_cell());

}  // namespace foundation::core::must_be_given_checks
