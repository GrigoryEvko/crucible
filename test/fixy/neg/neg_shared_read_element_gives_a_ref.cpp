// The two arms of the read door with_element of a SharedRead give an Option
// of a Ref of the element, so the Ref would outlive the call, and with it the
// share of the read.  The result of a read door holds no borrow, so the result
// twin of the door binds the arms and gives its reason.

#include <fixy/SharedRegion.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <cstddef>

namespace {
struct Cache final {};
struct ReadBrand final {};

[[maybe_unused]] bool read(::fixy::SharedRead<int, Cache, ReadBrand> const& shared) noexcept {
    auto const kept = shared.with_element(
        0uz,
        [](int const& value) noexcept {
            return ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(value)));
        },
        [] noexcept {
            return ::foundation::core::Option<::foundation::core::Ref<int const>>{::foundation::core::none};
        });
    return kept.is_some();
}
}  // namespace

int main() { return 0; }
