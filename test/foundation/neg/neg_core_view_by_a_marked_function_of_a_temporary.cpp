// CRUCIBLE_LIFETIMEBOUND on a parameter proves that the result names storage of the
// argument, so the result ends with a temporary argument.
//
// Violation: a name keeps the View that such a function gives for a temporary object,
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

[[nodiscard]] ::foundation::core::View<int const> view_of(Table const& table CRUCIBLE_LIFETIMEBOUND) noexcept {
    return table.items.view();
}

[[maybe_unused]] std::size_t read_past_the_expression() noexcept {
    ::foundation::core::View<int const> const kept = view_of(Table{});
    return kept.size();
}
}  // namespace

int main() { return 0; }
