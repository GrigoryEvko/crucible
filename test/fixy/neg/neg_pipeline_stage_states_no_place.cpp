// Negative compile test.  This file must fail to compile.
//
// The context of the second stage sets no mask, so the thread of the stage cannot
// begin near the thread that feeds the run.  Its body states nothing about its
// place.  Each stage mints on its own, the chain is well formed and the two threads
// have two brands: only the missing place is refused.
//
// Expected diagnostic: the mint of the pipeline finds no candidate, because
// StagesStateTheirPlace fails.

#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>

#include <utility>

namespace {

struct FakeChannel {};

struct FakeConsumer {
    using channel_type = FakeChannel;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] ::foundation::core::Option<int> try_pop() noexcept { return {}; }
};

struct FakeProducer {
    using channel_type = FakeChannel;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] bool try_push(int const&) noexcept { return false; }
};

inline void placed_by_its_context(FakeConsumer&&, FakeProducer&&) noexcept {}
inline void with_no_place(FakeConsumer&&, FakeProducer&&) noexcept {}

}  // namespace

int main() {
    const fixy::BgDrainCtx run_ctx{::foundation::effects::testing::bg()};
    const fixy::HotFgCtx foreground = ::foundation::effects::testing::foreground();
    auto first = fixy::concurrent::mint_stage<&placed_by_its_context>(run_ctx, FakeConsumer{}, FakeProducer{});
    auto second = fixy::concurrent::mint_stage<&with_no_place>(foreground, FakeConsumer{}, FakeProducer{});
    auto refused = fixy::concurrent::mint_pipeline(run_ctx, std::move(first), std::move(second));
    static_cast<void>(refused);
    return 0;
}
