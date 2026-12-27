// Negative compile test.  This file must fail to compile.
//
// The body of a stage under a context that sets no mask states two times that its
// thread keeps the CPUs of its starter.  The two reasons differ, so a reader cannot
// see which one holds.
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

constexpr fixy::concurrent::keeps_cpus_of_starter kFirst{"a foreground stage sets no mask"};
constexpr fixy::concurrent::keeps_cpus_of_starter kSecond{"the starter owns the CPUs"};

[[= kFirst]][[= kSecond]] void with_two_statements(FakeConsumer&&, FakeProducer&&) noexcept {}

}  // namespace

int main() {
    const fixy::BgDrainCtx run_ctx{::foundation::effects::testing::bg()};
    const fixy::HotFgCtx foreground = ::foundation::effects::testing::foreground();
    auto stage = fixy::concurrent::mint_stage<&with_two_statements>(foreground, FakeConsumer{}, FakeProducer{});
    auto refused = fixy::concurrent::mint_pipeline(run_ctx, std::move(stage));
    static_cast<void>(refused);
    return 0;
}
