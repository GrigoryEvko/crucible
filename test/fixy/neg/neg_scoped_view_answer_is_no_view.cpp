// Negative compile test.  This file must fail to compile.
//
// The mint of a view is the one test of the state of a carrier, and it answers
// with an Option.  A function that takes a view as its proof does not take the
// answer, so a caller that did not read the answer passes no proof on.
//
// Expected diagnostic: no matching function, because an Option is no view.

#include <fixy/ScopedView.h>

#include <type_traits>

namespace {
struct Carrier {
    bool ready = false;
};
struct Ready {};
constexpr bool view_ok(Carrier const& c, std::type_identity<Ready>) noexcept { return c.ready; }

template <class Brand>
[[nodiscard]] bool read_ready(::fixy::ScopedView<Carrier, Ready, Brand> view) noexcept {
    return view->ready;
}
}  // namespace

int main() {
    Carrier const carrier{};
    return read_ready(::fixy::mint_view<Ready>(carrier)) ? 0 : 1;
}
