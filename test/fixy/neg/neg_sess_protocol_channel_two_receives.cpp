// Negative-compile test.  This file must fail to compile.
//
// The answerer hears one question, and it asks for a second one before it answers.  The
// asker waits for the answer then, so both sides would wait.  The handle stands at a send,
// so it has no receive.
//
// Expected diagnostic: the handle at the send has no member recv.

#include <fixy/session/ProtocolChannel.h>

#include <foundation/Linear.h>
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

using ForkCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;
// One question and one answer.
using Proto = s::Send<int, s::Recv<int, s::End>>;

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
        [](auto head, auto const& /*view*/, auto const& own) noexcept {
            auto [question, answers] = std::move(head).recv(own);
            return std::move(answers).recv(own);
        });
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    return 0;
}
