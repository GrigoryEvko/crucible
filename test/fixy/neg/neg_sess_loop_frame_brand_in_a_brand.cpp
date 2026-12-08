// A loop context holds one brand at most.  A brand around a context that
// holds a brand has no spelling: the rebind of the inner context refuses a
// branded inner context, and the build stops.

#include <fixy/session/Handle.h>

namespace s = fixy::session;

namespace neg_sess_loop_frame_brand_in_a_brand_types {
struct OuterBody {};
struct InnerBody {};
}  // namespace neg_sess_loop_frame_brand_in_a_brand_types

using namespace neg_sess_loop_frame_brand_in_a_brand_types;

int main() {
    using Inner = s::detail::LoopFrame<void, void, InnerBody>;
    constexpr bool is_branded_twice =
        s::detail::rebind_inner_loop_ctx(^^s::detail::LoopFrame<void, void, OuterBody>, ^^Inner) != ^^void;
    static_cast<void>(is_branded_twice);
    return 0;
}
