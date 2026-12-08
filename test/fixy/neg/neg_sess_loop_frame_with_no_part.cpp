// A loop frame holds a set or a brand.  A frame with neither is a second
// spelling of its Loop, so the reader of the loop context refuses it, and
// the build stops.

#include <fixy/session/Handle.h>

namespace s = fixy::session;

namespace neg_sess_loop_frame_with_no_part_types {
struct Counter {
    static constexpr s::Network session_network = s::Network::Local;
    [[no_unique_address]] s::MoveOnlyResource move_only{};
};
}  // namespace neg_sess_loop_frame_with_no_part_types

using namespace neg_sess_loop_frame_with_no_part_types;

using Pings = s::Loop<s::Send<int, s::Continue>>;
using Choice = s::Select<s::Send<int, s::End>, s::End>;

int main() {
    constexpr bool is_admitted = s::AdmitsLocalChoice<Counter, Choice, s::detail::LoopFrame<Pings, void, void>>;
    static_cast<void>(is_admitted);
    return 0;
}
