// A body copies the run of a frame of three elements into the run of a frame of
// four elements.  The two types give two counts that differ, so no call could
// copy one run into the other, and the copy does not compile.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <utility>

int main() {
    auto source = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 3>);
    auto target = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    source.with_mut([&target](auto in) noexcept {
        target.with_mut([&in](auto out) noexcept { ::foundation::core::copy(std::move(out), in); });
    });
    return 0;
}
