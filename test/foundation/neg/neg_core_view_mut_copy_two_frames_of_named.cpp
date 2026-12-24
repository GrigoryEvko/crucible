// A body copies the run of one frame into a named ViewMut of another frame.  The
// copy takes its target by value, as fill does, so a named ViewMut would need a
// copy, and a copy would be a second writer of the run.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

int main() {
    auto source = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    auto target = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    source.with_mut([&target](auto in) noexcept {
        target.with_mut([&in](auto out) noexcept { ::foundation::core::copy(out, in); });
    });
    return 0;
}
