// The two ends of a cycle of two sessions in static slots, as in the attack
// two_forked_sessions_in_a_cycle of test/fixy/test_session_handle_attacks.cpp.
// Each session gives its end to a slot, and the other session takes it.  A
// side that holds the end of the other session and waits on its own end waits
// for a message that only the other side sends after its own wait ends, so the
// two sides wait in a cycle.  A slot has no frame, so no fork tree and no check
// of a cycle sees an end in it.  The kind static-linear of the rule
// must-consume refuses each slot of base types that holds an end, also in a
// base file.  In this quarantined file, the kind loan-key-static of the rule
// process-wide-state refuses each slot too, because a session handle is an
// owner of the base with an end.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {

namespace s = ::fixy::session;
namespace eff = ::foundation::effects;

struct Ping {
    int value = 0;
};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int bytes = 0;
};
using Proto = s::Send<Ping, s::End>;

[[nodiscard]] auto open_end() noexcept {
    const ::fixy::TestRunnerCtx ctx{eff::testing::test()};
    return s::mint_session<Proto>(ctx, Wire{});
}

using CycleEnd = decltype(open_end());

// The fixture states the two slots in one declaration, so its errors stand at
// one line.
::fixy::FixedList<CycleEnd, 1> g_cycle_end_a, g_cycle_end_b;

// The body of each session gives its end away to the slot of the session.
void give_end(::fixy::FixedList<CycleEnd, 1>& slot, CycleEnd end) noexcept {
    static_cast<void>(slot.append(std::move(end)).expect("the slot holds no end"));
}

// The body of the other session takes the end out of the slot.
[[nodiscard]] CycleEnd take_end(::fixy::FixedList<CycleEnd, 1>& slot) noexcept {
    return slot.take_last().expect("the session gave its end to the slot");
}

}  // namespace

int main() {
    give_end(g_cycle_end_a, open_end());
    give_end(g_cycle_end_b, open_end());
    CycleEnd end_of_a = take_end(g_cycle_end_b);
    CycleEnd end_of_b = take_end(g_cycle_end_a);
    std::move(end_of_a).detach(s::detach_reason::TestInstrumentation{});
    std::move(end_of_b).detach(s::detach_reason::TestInstrumentation{});
    return 0;
}
