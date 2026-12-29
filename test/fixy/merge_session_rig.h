#pragma once

// The sessions over the ends of a merge channel for test_merge_session and test_merge_session_race.
// Each helper runs a session to its exit and gives the proof of the close of its end.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/channels/SubstrateSessionBridge.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/session/Handle.h>

#include <foundation/effects/Ctx.h>

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace merge_session_rig {

namespace c = ::fixy::concurrent;
namespace ch = ::fixy::channels;
namespace eff = ::foundation::effects;
namespace s = ::fixy::session;

inline constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
inline constexpr eff::Alloc kAlloc = eff::testing::test().alloc;
using Item = std::uint32_t;

template <class Ctx, class Pole>
[[nodiscard]] auto open_sender(Ctx const& ctx, Pole pole) noexcept {
    return ch::mint_substrate_session<typename Pole::channel_type, ch::Direction::Producer>(ctx, std::move(pole));
}
template <class Ctx, class Pole>
[[nodiscard]] auto open_receiver(Ctx const& ctx, Pole pole) noexcept {
    return ch::mint_substrate_session<typename Pole::channel_type, ch::Direction::Consumer>(ctx, std::move(pole));
}

// Sends one item, while the consumer receives, and gives the session at its next choice.
template <class Ctx, class Head>
[[nodiscard]] Head send_one(Ctx const& ctx, Head at_choice, Item item) noexcept {
    return std::move(at_choice).template select<0>(ctx).send(ctx, item).template expect<Head>(
        "the consumer receives to its exit");
}

// Sends each item of first to first + count - 1 over a producer, and gives the proof of its close.
template <class Ctx, class Pole>
[[nodiscard]] auto send_each(Ctx const& ctx, Pole pole, Item first, Item count) noexcept {
    auto head = open_sender(ctx, std::move(pole));
    ::fixy::Option<decltype(head)> at_choice = ::fixy::some(std::move(head));
    for (Item item = first; item < first + count; ++item)
        at_choice.fill(send_one(ctx, at_choice.take().expect("the loop holds the session"), item));
    return at_choice.take().expect("the loop holds the session").template select<1>(ctx).close().close();
}

// Receives to the exit and calls take with each item.  It gives the proof of the close of the consumer.
template <class Ctx, class Pole, class Take>
[[nodiscard]] auto receive_each(Ctx const& ctx, Pole pole, Take const& take) noexcept {
    auto head = open_receiver(ctx, std::move(pole));
    using Head = decltype(head);
    using Step = ::fixy::OneOf<Head, Pole>;
    ::fixy::Option<Head> at_choice = ::fixy::some(std::move(head));
    for (;;) {
        Step step = at_choice.take()
                        .expect("the loop holds the session")
                        .branch(ctx, [&ctx, &take](auto branch) noexcept -> Step {
                            if constexpr (std::same_as<typename decltype(branch)::protocol, s::End>) {
                                return std::move(branch).close();
                            } else {
                                auto [item, next] = std::move(branch).recv(ctx);
                                take(item);
                                return std::move(next);
                            }
                        });
        if (step.template is<Pole>())
            return std::move(step).template expect<Pole>("the test above found the consumer").close();
        at_choice.fill(std::move(step).template expect<Head>("the test above found a next choice"));
    }
}

}  // namespace merge_session_rig
