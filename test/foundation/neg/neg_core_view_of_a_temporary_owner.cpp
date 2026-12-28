// A temporary object ends with its full expression, and it takes the storage of its
// owner with it.
//
// Violation: a name keeps the View that a getter of a temporary object gives, and the
// program reads it in the next statement.  The getter has no deleted twin.
//
// Expected diagnostic: the borrow check names the read and the end of the temporary.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <cstddef>

namespace {
class Table {
public:
    [[nodiscard]] ::foundation::core::View<int const> view() const noexcept { return items_.view(); }

private:
    ::foundation::core::HeapArray<int> items_{};
};

[[maybe_unused]] std::size_t read_past_the_expression() noexcept {
    ::foundation::core::View<int const> const kept = Table{}.view();
    return kept.size();
}
}  // namespace

int main() { return 0; }
