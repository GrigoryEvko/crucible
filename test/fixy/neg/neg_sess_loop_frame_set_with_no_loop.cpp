// A loop frame holds the set that a loop starts with only beside that
// Loop.  A set with no Loop names no loop that gives it back, so the reader
// of the loop context refuses it, and the build stops.

#include <fixy/session/Handle.h>

namespace s = fixy::session;

namespace neg_sess_loop_frame_set_with_no_loop_types {
struct Counter {
    static constexpr s::Network session_network = s::Network::Local;
    [[no_unique_address]] s::MoveOnlyResource move_only{};
};
struct Region {};
}  // namespace neg_sess_loop_frame_set_with_no_loop_types

using namespace neg_sess_loop_frame_set_with_no_loop_types;

using HoldsRegion = ::foundation::permissions::PermSet<Region>;
using Choice = s::Select<s::Send<int, s::End>, s::End>;

int main() {
    constexpr bool is_admitted = s::AdmitsLocalChoice<Counter, Choice, s::detail::LoopFrame<void, HoldsRegion, void>>;
    static_cast<void>(is_admitted);
    return 0;
}
