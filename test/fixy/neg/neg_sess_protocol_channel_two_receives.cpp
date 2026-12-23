// Negative-compile test.  This file must fail to compile.
//
// The answerer hears one question, and it asks for a second one before it answers.  The
// asker waits for the answer then, so both sides would wait.  The handle stands at a send,
// so it has no receive.
//
// Expected diagnostic: the handle at the send has no member recv.

#include <fixy/session/ProtocolChannel.h>

#include <foundation/Linear.h>
#include <foundation/core/Fatal.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {

namespace s = ::fixy::session;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

struct Asker;
struct Answerer;
struct Both {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<Asker, Answerer>;
};
struct Asker {
    using permission_row = eff::Row<>;
    using permission_parent = Both;
};
struct Answerer {
    using permission_row = eff::Row<>;
    using permission_parent = Both;
};

using ForkCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
// One question and one answer.
using Proto = s::Send<int, s::Recv<int, s::End>>;

// The body states its result, so the gate of the mint does not compile it.
struct HearTwoTimes final {
    template <class Position, class Pole, class Loop, class Policy, class Set, class View, class Ctx>
    [[nodiscard]] s::SessionHandle<s::End, Pole, Loop, Policy, Set>
    operator()(s::SessionHandle<Position, Pole, Loop, Policy, Set> head, View const& /*view*/,
               Ctx const& own) noexcept {
        auto [question, answers] = std::move(head).recv(own);
        static_cast<void>(std::move(answers).recv(own));
        ::foundation::core::fatal("a second question has no step in the protocol");
    }
};

}  // namespace

int main() {
    ForkCtx const ctx{eff::testing::bg()};
    auto back = s::mint_forked_channel<Proto, Asker, Answerer>(
        ctx, perm::mint_permission_root<Both>(),
        [](auto head, auto const& /*view*/, auto const& own) noexcept {
            auto [answer, at_end] = std::move(head).send(own, 1).recv(own);
            static_cast<void>(answer);
            return std::move(at_end);
        },
        HearTwoTimes{});
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    return 0;
}
