// The end of an enumerate loop over a branded view is the End of its loop,
// which gives no read and no step.  So a read of the end, which would read an
// element past the count of the view, does not compile.  The body states its
// result type, so the mint admits it and the read is the one refusal.

#include <foundation/core/Branded.h>

#include <cstddef>

int main() {
    ::foundation::core::FixedArray<int, 4> values{1, 2, 3, 4};
    std::size_t const size =
        ::foundation::core::mint_branded_scope(values.view(), [](auto view) noexcept -> std::size_t {
            auto const end = view.enumerate().end();
            return sizeof(*end);
        });
    return static_cast<int>(size);
}
