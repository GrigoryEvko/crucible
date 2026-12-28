// The own bytes of a temporary object end with its full expression, also when its class
// has no destructor.  A window of a View of the bytes names the same bytes.
//
// Violation: a name keeps such a window, and the program reads it in the next statement.
//
// Expected diagnostic: the borrow check names the read and the end of the temporary.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <cstddef>

namespace {
struct Digest {
    ::foundation::core::FixedArray<int, 4> words{};
    [[nodiscard]] ::foundation::core::View<int const> view() const noexcept { return words.view(); }
};

[[maybe_unused]] std::size_t read_past_the_expression() noexcept {
    ::foundation::core::View<int const> const kept = Digest{}.view().window(0, 2).expect("the window fits");
    return kept.size();
}
}  // namespace

int main() { return 0; }
