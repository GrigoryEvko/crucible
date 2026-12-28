// The mark CRUCIBLE_LIFETIMEBOUND stands on the second parameter alone.  So a temporary in
// the first place is a correct argument, and the result ends with a temporary in the
// second place.
//
// Violation: a name keeps the View that the function gives for a temporary second object,
// and the program reads it in the next statement.
//
// Expected diagnostic: the borrow check names the read and the end of the temporary.

#include <foundation/Lifetime.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <cstddef>

namespace {
struct Table {
    ::foundation::core::HeapArray<int> items{};
};

[[nodiscard]] ::foundation::core::View<int const> view_of_second(Table const& /*first*/,
                                                                 Table const& second CRUCIBLE_LIFETIMEBOUND) noexcept {
    return second.items.view();
}

[[maybe_unused]] std::size_t read_past_the_expression(Table const& table) noexcept {
    ::foundation::core::View<int const> const live = view_of_second(Table{}, table);
    ::foundation::core::View<int const> const kept = view_of_second(table, Table{});
    return live.size() + kept.size();
}
}  // namespace

int main() { return 0; }
