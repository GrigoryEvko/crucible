// Negative compile test.  This file must fail to compile.
//
// The graph declares two stages joined by one edge, and the call
// supplies one stage.  The graph is well formed; the mint gate's second
// clause, that the supplied pack is the graph's stage pack, is what
// refuses.

#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>

#include <utility>

namespace {

namespace cc = fixy::concurrent;

// The edge of the graph joins two handles on one channel, so the graph
// is well formed and only the pack of stages can refuse.
template <typename T>
struct FakeChannel {};

template <typename T>
struct FakeConsumer {
    using channel_type = FakeChannel<T>;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] ::foundation::core::Option<T> try_pop() noexcept { return {}; }
};

template <typename T>
struct FakeProducer {
    using channel_type = FakeChannel<T>;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] bool try_push(T const&) noexcept { return false; }
};

constexpr cc::keeps_cpus_of_starter kNoMask{"a foreground stage sets no mask"};
[[= kNoMask]] inline void pass_through(FakeConsumer<int>&&, FakeProducer<int>&&) noexcept {}

using PlainStage = cc::Stage<&pass_through, fixy::HotFgCtx>;
using TwoStageGraph = cc::StageGraph<cc::StagePack<PlainStage, PlainStage>, cc::EdgePack<cc::StageEdge<0, 1>>>;

}  // namespace

int main() {
    fixy::HotFgCtx ctx = ::foundation::effects::testing::foreground();
    auto only_stage = cc::mint_stage<&pass_through>(ctx, FakeConsumer<int>{}, FakeProducer<int>{});

    const fixy::BgDrainCtx coordinator{::foundation::effects::testing::bg()};
    auto bad = cc::mint_pipeline_dag(coordinator, TwoStageGraph{}, std::move(only_stage));
    (void)bad;
    return 0;
}
