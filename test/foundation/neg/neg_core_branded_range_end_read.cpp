// The end of the indexes of a branded view is the End of its loop, which
// gives no read and no step.  So a read of the end, which would make an index
// past the count of the view, does not compile.  The body states its result
// type, so the mint admits it and the read is the one refusal.

#include <foundation/core/Branded.h>

#include <cstddef>

int main() {
    ::foundation::core::FixedArray<int, 4> values{1, 2, 3, 4};
    std::size_t const position =
        ::foundation::core::mint_branded_scope(values.view(), [](auto view) noexcept -> std::size_t {
            auto const end = view.indices().end();
            return (*end).raw();
        });
    return static_cast<int>(position);
}
