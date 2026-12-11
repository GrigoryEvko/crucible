// Negative compile test.  This file must fail to compile.
//
// The indexed branch calls the read of the word of the peer again while no
// word is there, and a call is no consume.  A read that holds a linear end by
// move would end it with no consume, so the indexed branch refuses the read
// at its linear twin (LinearBody of foundation/core/DoorGates.h).
//
// Expected diagnostic: the deleted indexed branch, with the reason of a body
// that holds a linear value.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <foundation/Linear.h>

#include <cstddef>
#include <utility>

namespace neg_sess_branch_indexed_read_holds_linear_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    std::size_t queued = 0;
};
using Choice = s::Offer<s::End, s::End>;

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
}  // namespace neg_sess_branch_indexed_read_holds_linear_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_branch_indexed_read_holds_linear_types;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Choice>(ctx, Wire{});
    End end{7};
    std::move(head).branch_indexed(
        [held = std::move(end)](Wire& wire) noexcept -> ::fixy::Option<::fixy::session::LabelWord> {
            return ::fixy::some(::fixy::session::LabelWord{wire.queued + static_cast<std::size_t>(held.handle)});
        },
        [](auto, auto at_end) noexcept { static_cast<void>(std::move(at_end).close()); });
    return 0;
}
