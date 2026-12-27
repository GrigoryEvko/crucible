// Negative compile test.  This file must fail to compile.
//
// The linear mint of a view tests the state of the carrier too, and it answers
// with an Option of the token.  A transition that consumes the token does not
// take the answer, so a caller that did not read the answer runs no transition.
//
// Expected diagnostic: no matching function, because an Option is no token.

#include <fixy/ScopedView.h>

#include <type_traits>
#include <utility>

namespace {
struct Carrier {
    bool ready = false;
};
struct Ready {};
constexpr bool view_ok(Carrier const& c, std::type_identity<Ready>) noexcept { return c.ready; }

template <class Brand>
[[nodiscard]] bool consume_ready(::fixy::LinearScopedView<Carrier, Ready, Brand>&& token) noexcept {
    return std::move(token).consume()->ready;
}
}  // namespace

int main() {
    Carrier const carrier{};
    return consume_ready(::fixy::mint_linear_view<Ready>(carrier)) ? 0 : 1;
}
