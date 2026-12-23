// A place of storage is a class of the base.  A class outside the base can carry
// the statement of a place, the brand and the handle, and the gate of a mint still
// refuses its token: a file outside the base makes no storage for an owner.

#include <foundation/Brand.h>
#include <foundation/core/Ref.h>

namespace neg_storage {

class[[= ::foundation::core::allocation_place{}]] OwnPlace {
public:
    using brand_type = ::foundation::brand::DefaultBrand;

    OwnPlace() noexcept {}
    OwnPlace(OwnPlace const&) noexcept {}
    [[nodiscard]] ::foundation::core::detail::NoHandle storage_handle() const noexcept { return {}; }
};

}  // namespace neg_storage

int main() {
    auto const box = ::foundation::core::mint_box<int>(neg_storage::OwnPlace{}, 7);
    return *box;
}
