// A copy between two frames takes a bool for its store fact.  A store fact is a
// type, and no value of the run makes one, so the call finds no copy.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <utility>

int main() {
    auto source = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    auto target = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    source.with_mut([&target](auto in) noexcept {
        target.with_mut([&in](auto out) noexcept { ::foundation::core::copy(std::move(out), in, true); });
    });
    return 0;
}
