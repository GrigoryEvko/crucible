// take_next steps the cursor that a holder keeps.  A const cursor of an
// enumerate loop over a branded view keeps no step, so a take from it does
// not compile.  The body states its result type, so the mint admits it and
// the take is the one refusal.

#include <foundation/core/Branded.h>

int main() {
    ::foundation::core::FixedArray<int, 4> values{1, 2, 3, 4};
    bool const is_taken = ::foundation::core::mint_branded_scope(values.view(), [](auto view) noexcept -> bool {
        auto const cursor = view.enumerate().begin();
        return take_next(cursor).is_some();
    });
    return static_cast<int>(is_taken);
}
