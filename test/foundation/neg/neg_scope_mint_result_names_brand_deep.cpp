// A scope mint whose return type is scope_result_t gives a pair whose second
// part is a pair that holds a value of its brand.  The brand sits at a depth
// of the template arguments, and the return type refuses the result.

#include <foundation/core/ScopeMint.h>

namespace {

template <class Brand>
struct Held final {
    using brand_type = Brand;
    unsigned raw = 0;
};

template <class First, class Second>
struct Pair final {
    First first{};
    Second second{};
};

template <class... Refused>
concept NamesNoArgument = sizeof...(Refused) == 0;

template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...>
[[nodiscard]] constexpr ::foundation::core::scope_result_t<Fresh, Pair<unsigned, Pair<unsigned, Held<Fresh> const>>>
mint_pair() noexcept {
    return Pair<unsigned, Pair<unsigned, Held<Fresh> const>>{};
}

}  // namespace

int main() {
    auto const pair = mint_pair();
    return static_cast<int>(pair.first);
}
