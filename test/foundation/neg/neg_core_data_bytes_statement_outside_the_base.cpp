// A class outside the base states names_data_bytes{} (the erased object of
// foundation/core/Frame.h) and holds a pointer to void.  The walk of an erased
// object trusts the statement only on a class of the base.  So the pointer is
// an erased object, and the element door of a keyed holder refuses a body that
// captures the class.

#include <foundation/core/Array.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <type_traits>

namespace core = ::foundation::core;

namespace {

struct TableBrand final {};

// The argument gives the type of the pointer, so Cookie<void> holds a pointer
// to void.
template <class Target>
class[[= core::names_data_bytes{}]] Cookie final {
public:
    [[nodiscard]] bool is_empty() const noexcept { return address_ == nullptr; }

private:
    std::add_pointer_t<Target> address_{};
};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    core::Keyed<core::MaskedArray<std::uint32_t>, TableBrand> table{
        core::mint_masked_array<std::uint32_t>(alloc, core::MaskedCount::constant<8>())};
    Cookie<void> const cookie{};
    table.with_masked(3, [&cookie](std::uint32_t& slot) noexcept { slot = cookie.is_empty() ? 1 : 2; });
    return static_cast<int>(table.read_masked(3));
}
