// A body reads a Result of the copy between two frames of one fixed extent.  The
// type gives the two runs one count, so this copy cannot fail and gives nothing.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <utility>

int main() {
    auto source = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    auto target = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    source.with_mut([&target](auto in) noexcept {
        target.with_mut([&in](auto out) noexcept {
            bool const is_copied = ::foundation::core::copy(std::move(out), in).is_ok();
            static_cast<void>(is_copied);
        });
    });
    return 0;
}
