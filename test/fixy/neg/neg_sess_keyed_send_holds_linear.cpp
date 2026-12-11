// Negative compile test.  This file must fail to compile.
//
// A keyed send calls the write of its label word again while the write has
// no room, and a call is no consume.  A write that holds a linear end by move
// would end it with no consume, so the keyed send refuses the write at its
// linear twin (LinearBody of foundation/core/DoorGates.h).
//
// Expected diagnostic: the deleted keyed send, with the reason of a body that
// holds a linear value.

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Projection.h>

#include <foundation/Linear.h>

#include <cstddef>
#include <utility>

// These types have external linkage, because the label word is the stable
// id of the label key.
namespace neg_sess_keyed_send_holds_linear_types {
namespace s = ::fixy::session;
struct Hello {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    std::size_t last_word = 0;
};
using Proto = s::Send<s::Labelled<Hello, int>, s::End>;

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
}  // namespace neg_sess_keyed_send_holds_linear_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_keyed_send_holds_linear_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    End end{7};
    auto at_value = std::move(head).send([held = std::move(end)](Wire& wire, s::LabelWord& word) noexcept {
        wire.last_word = std::to_underlying(word) + static_cast<std::size_t>(held.handle);
        return true;
    });
    std::move(at_value).detach(s::detach_reason::TestInstrumentation{});
    return 0;
}
