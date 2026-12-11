// Negative compile test.  This file must fail to compile.
//
// A receive calls its read again while nothing is there, and a call is no
// consume.  A read that holds a linear end by move would end it with no
// consume, so the receive refuses the read at its linear twin (LinearBody of
// foundation/core/DoorGates.h).
//
// Expected diagnostic: the deleted receive, with the reason of a body that
// holds a linear value.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <foundation/Linear.h>

#include <utility>

namespace neg_sess_recv_read_holds_linear_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int queued = 0;
};
using Proto = s::Recv<int, s::End>;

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
}  // namespace neg_sess_recv_read_holds_linear_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_recv_read_holds_linear_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    End end{7};
    auto [value, at_end] = std::move(head).recv([held = std::move(end)](Wire& wire) noexcept -> ::fixy::Option<int> {
        return ::fixy::some(wire.queued + held.handle);
    });
    (void)std::move(at_end).close();
    return value;
}
