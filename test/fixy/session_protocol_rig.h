#pragma once

// The parts that the tests of the channel of a protocol share (fixy/session/ProtocolChannel.h):
// the fork of the two sides, a dialog and a stream with their values, the loop of a side that
// serves until its peer ends, and the counts that the two sides give the test.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/ProtocolChannel.h>

#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <concepts>
#include <cstdint>
#include <utility>

namespace {

// The tags of the fork: the self side is the left child, and the peer is the right one.
// The other tests of a fork give their tags the same names, because a ledger of the base
// counts one line for each name of a tag that a fork takes.
namespace fork_tags {
struct Left;
struct Right;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Left {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
}  // namespace fork_tags

}  // namespace

namespace protocol_channel_test {

namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;
namespace s = ::fixy::session;

// The context of a fork whose sides only spin while they wait, and of one whose sides nap.
using ForkCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using NapCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Div>>;

// Runs the two bodies over the channel of the protocol, in the context of the fork.
template <class Proto, class Ctx = ForkCtx, class SelfBody, class PeerBody>
void run_channel(SelfBody self_body, PeerBody peer_body) {
    Ctx const ctx{eff::testing::bg()};
    auto back = s::mint_forked_channel<Proto, fork_tags::Left, fork_tags::Right>(
        ctx, perm::mint_permission_root<fork_tags::Whole>(), std::move(self_body), std::move(peer_body));
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
}

struct Question {
    std::uint64_t number = 0;
    [[nodiscard]] bool operator==(Question const&) const noexcept = default;
};
struct Answer {
    std::uint64_t number = 0;
    std::uint64_t square = 0;
    [[nodiscard]] bool operator==(Answer const&) const noexcept = default;
};

// Questions and answers until the asker ends.
using Dialog = s::Loop<s::Select<s::Send<Question, s::Recv<Answer, s::Continue>>, s::End>>;
// Questions with no answer.
using Stream = s::Loop<s::Select<s::Send<Question, s::Continue>, s::End>>;

[[nodiscard]] constexpr Answer answer_to(Question question) noexcept {
    return {.number = question.number, .square = question.number * question.number};
}
[[nodiscard]] constexpr Question question_at(std::uint64_t number) noexcept { return {.number = number * 3 + 1}; }

// The handle at the end of the session of a handle.
template <class Handle>
struct EndOf;
template <class Proto, class Resource, class Loop, class Policy, class Set>
struct EndOf<s::SessionHandle<Proto, Resource, Loop, Policy, Set>> {
    using type = s::SessionHandle<s::End, Resource, Loop, Policy, Set>;
};
template <class Handle>
using end_of_t = typename EndOf<Handle>::type;

// Runs the body of a loop until the peer ends it.  The step takes the handle of a branch that
// goes on, and gives the handle of the next round.
template <class Head, class Ctx, class Step>
[[nodiscard]] end_of_t<Head> serve(Head head, Ctx const& ctx, Step step) noexcept {
    using Ended = end_of_t<Head>;
    using Round = ::fixy::OneOf<Head, Ended>;
    while (true) {
        Round round = std::move(head).branch(ctx, [&step](auto entered) noexcept -> Round {
            if constexpr (std::same_as<decltype(entered), Ended>) {
                return Round{std::move(entered)};
            } else {
                return Round{step(std::move(entered))};
            }
        });
        if (round.template is<Ended>()) return std::move(round).template expect<Ended>("the peer ended the loop");
        head = std::move(round).template expect<Head>("the loop goes on");
    }
}

// One count of each side.  Each count has one writer, and the test reads it after the join.
struct CountsBrand {};
struct Counts : ::foundation::Pinned<Counts> {
    using brand_type = CountsBrand;
    ::fixy::Atomic<std::uint64_t> asker{0};
    ::fixy::Atomic<std::uint64_t> answerer{0};
};
using CountsRef = ::fixy::Ref<Counts, CountsBrand>;

}  // namespace protocol_channel_test
