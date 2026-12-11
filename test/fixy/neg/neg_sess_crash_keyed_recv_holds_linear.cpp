// Negative compile test.  This file must fail to compile.
//
// A keyed reception of a crash session calls the poll of its label word
// again while no word is there, and a call is no consume.  A poll that holds
// a linear end by move would end it with no consume, so the keyed reception
// of the crash session refuses the poll at its linear twin (LinearBody of
// foundation/core/DoorGates.h).
//
// Expected diagnostic: the deleted keyed reception of the crash handle, with
// the reason of a body that holds a linear value.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/CrashTransport.h>
#include <fixy/session/Projection.h>

#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <utility>

// These types have external linkage.  The session folds their stable ids,
// and a stable id refuses a type with internal linkage.
namespace neg_sess_crash_keyed_recv_holds_linear_types {
namespace s = ::fixy::session;
struct Alice {};
struct Bob {};
struct Hello {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    std::size_t queued = 0;
};
using Proto = s::Recv<s::Labelled<Hello, int>, s::End>;

struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] End {
    int handle = 0;
    constexpr explicit End(int value) noexcept : handle{value} {}
    constexpr End(End&&) noexcept = default;
    constexpr End& operator=(End&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    End(End const&) = delete("a linear end of the fixture does not copy");
    End& operator=(End const&) = delete("a linear end of the fixture does not copy");
};
}  // namespace neg_sess_crash_keyed_recv_holds_linear_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_crash_keyed_recv_holds_linear_types;
    s::CrashCell<Bob, Alice> cell;
    s::CrashCell<Alice, Bob> own;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto handle =
        s::mint_crash_session<Proto, Alice, Bob, s::ReliableSet<Bob>>(ctx, Wire{}, cell, s::mint_crash_writer(own));
    End end{7};
    auto at_value = std::move(handle).recv([held = std::move(end)](Wire& wire) noexcept -> ::fixy::Option<std::size_t> {
        return ::fixy::some(wire.queued + static_cast<std::size_t>(held.handle));
    });
    (void)std::move(at_value).crash(s::CrashCause::Abort);
    return 0;
}
