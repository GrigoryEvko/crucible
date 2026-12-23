// Negative-compile test.  This file must fail to compile.
//
// A dialog has one message under way.  The asker sends its second question before it has
// heard the answer to the first one.  The handle stands at a receive then, so it has no send.
//
// Expected diagnostic: the handle at the receive has no member send.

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
            auto waits = std::move(head).send(own, 1);
            return std::move(waits).send(own, 2);
        },
        [](auto head, auto const& /*view*/, auto const& own) noexcept {
            auto [question, answers] = std::move(head).recv(own);
            return std::move(answers).send(own, question + 1);
        });
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    return 0;
}
