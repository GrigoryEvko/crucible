// Negative compile test.  This file must fail to compile.
//
// The context of the stage sets the mask of its thread, and the body states that the
// thread keeps the CPUs of its starter.  A unit that sees only a declaration of the
// body with no statement gives the stage a place near its feeder.  So no unit
// compiles the statement, and two units never disagree on the place.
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

constexpr fixy::concurrent::keeps_cpus_of_starter kStatement{"the starter owns the CPUs"};

[[= kStatement]] void against_its_context(FakeConsumer&&, FakeProducer&&) noexcept {}

}  // namespace

int main() {
    const fixy::BgDrainCtx run_ctx{::foundation::effects::testing::bg()};
    auto stage = fixy::concurrent::mint_stage<&against_its_context>(run_ctx, FakeConsumer{}, FakeProducer{});
    auto refused = fixy::concurrent::mint_pipeline(run_ctx, std::move(stage));
    static_cast<void>(refused);
    return 0;
}
