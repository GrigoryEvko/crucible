// Negative compile test.  This file must fail to compile.
//
// The refusal of a test channel on a full table of the watch gives back the
// two Resources of the call.  It is linear, so a caller takes the Resources
// out of it.  An arm that takes the Resources out and discards them would
// drop the two Resources in silence.  The refusal and the Resources that it
// gives back are [[nodiscard]], so the compiler refuses the discard.

#include <fixy/Ctx.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>

#include <foundation/effects/Ctx.h>

#include <utility>

namespace s = ::fixy::session;

namespace {

struct LeftWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int words = 0;
};
struct RightWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int words = 0;
};

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    return s::mint_test_channel<s::End>(test, LeftWire{}, RightWire{})
        .match(
            [](auto ends) noexcept {
                static_cast<void>(std::move(ends.self).close());
                static_cast<void>(std::move(ends.peer).close());
                return 0;
            },
            [](auto refusal) noexcept {
                std::move(refusal).take_resources();
                return 1;
            });
}
