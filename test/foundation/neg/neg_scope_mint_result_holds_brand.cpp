// A scope mint whose return type is scope_result_t and whose own gate states
// nothing about its result gives a value of its brand.  The return type
// refuses the result, so the brand cannot leave the call.

#include <foundation/core/ScopeMint.h>

namespace {

template <class Brand>
struct Held final {
    using brand_type = Brand;
    unsigned raw = 0;
};

template <class... Refused>
concept NamesNoArgument = sizeof...(Refused) == 0;

template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...>
[[nodiscard]] constexpr ::foundation::core::scope_result_t<Fresh, Held<Fresh>> mint_held() noexcept {
    return Held<Fresh>{};
}

}  // namespace

int main() {
    auto const held = mint_held();
    return static_cast<int>(held.raw);
}
