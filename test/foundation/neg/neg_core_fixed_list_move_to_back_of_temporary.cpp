// move_to_back_if gives a Ref into the list.  The Ref of a temporary list
// dangles at the end of the full expression, so the door refuses a temporary
// list, and the refusal gives the reason.

#include <foundation/core/List.h>

int main() {
    using List = ::foundation::core::FixedList<int, 4>;
    return static_cast<int>(List{}.move_to_back_if([](int const& element) noexcept { return element == 1; }).is_some());
}
