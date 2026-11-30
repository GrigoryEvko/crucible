// The maker fixed_array_owner value-initializes each element, so an element
// with no default constructor has no holder of a FixedArray from that maker
// alone, and the gate of the mint of a holder refuses the maker.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

namespace {

struct NoDefault final {
    int value;
    explicit NoDefault(int given) noexcept : value{given} {}
};

}  // namespace

int main() {
    auto holder = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<NoDefault, 4>);
    return static_cast<int>(holder.size());
}
