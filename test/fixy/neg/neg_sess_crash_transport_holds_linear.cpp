// Negative compile test.  This file must fail to compile.
//
// A crash session calls its write again while the write has no room, and a
// call is no consume.  A write that holds a linear end by move would end it
// with no consume, so the send of the crash session refuses the write at its
// linear twin (LinearBody of foundation/core/DoorGates.h).
//
// Expected diagnostic: the deleted send of the crash handle, with the reason
// of a body that holds a linear value.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/CrashTransport.h>

#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>

#include <utility>

// These types have external linkage.  The session folds their stable ids,
// and a stable id refuses a type with internal linkage.
namespace neg_sess_crash_transport_holds_linear_types {
namespace s = ::fixy::session;
struct Alice {};
struct Bob {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int last_sent = 0;
};
using Proto = s::Send<int, s::End>;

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
}  // namespace neg_sess_crash_transport_holds_linear_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_crash_transport_holds_linear_types;
    s::CrashCell<Bob, Alice> cell;
    s::CrashCell<Alice, Bob> own;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto handle =
        s::mint_crash_session<Proto, Alice, Bob, s::ReliableSet<Bob>>(ctx, Wire{}, cell, s::mint_crash_writer(own));
    End end{7};
    auto sent = std::move(handle).send(1, [held = std::move(end)](Wire& wire, int& value) noexcept {
        wire.last_sent = value + held.handle;
        return true;
    });
    (void)std::move(sent.next).close();
    return 0;
}
