// Negative compile test.  This file must fail to compile.
//
// A graph of two stages under a context that sets no mask.  The body of the first
// stage states that its thread keeps the CPUs of its starter, and the body of the
// second stage states nothing.  The one edge is valid, so only the missing place of
// the second stage is refused.
//
// Expected diagnostic: the mint of the graph finds no candidate, because
// GraphStagesStateTheirPlace fails.

#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>

#include <utility>

namespace {

namespace cc = fixy::concurrent;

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

constexpr cc::keeps_cpus_of_starter kStatement{"the context of this fixture sets no mask"};

[[= kStatement]] inline void with_a_statement(FakeConsumer&&, FakeProducer&&) noexcept {}
inline void with_no_place(FakeConsumer&&, FakeProducer&&) noexcept {}

using TwoStageGraph = cc::StageGraph<
    cc::StagePack<cc::Stage<&with_a_statement, fixy::HotFgCtx>, cc::Stage<&with_no_place, fixy::HotFgCtx>>,
    cc::EdgePack<cc::StageEdge<0, 1>>>;

}  // namespace

int main() {
    const fixy::BgDrainCtx run_ctx{::foundation::effects::testing::bg()};
    const fixy::HotFgCtx foreground = ::foundation::effects::testing::foreground();
    auto first = cc::mint_stage<&with_a_statement>(foreground, FakeConsumer{}, FakeProducer{});
    auto second = cc::mint_stage<&with_no_place>(foreground, FakeConsumer{}, FakeProducer{});
    auto refused = cc::mint_pipeline_dag(run_ctx, TwoStageGraph{}, std::move(first), std::move(second));
    static_cast<void>(refused);
    return 0;
}
