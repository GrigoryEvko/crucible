// Negative compile test.  This file must fail to compile.
//
// Two stages of one pipeline name the context of the thread of their stage
// with one stage brand.  The two stage threads of one run would then have one
// brand, so the brand would not tell the two threads apart.  Each stage mints
// on its own, and the chain is well formed: only the brand is refused.
//
// Expected diagnostic: the mint of the pipeline finds no candidate, because
// StagesNameDistinctThreads fails.

#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>

#include <utility>

namespace {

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

// The one stage brand that the two bodies name.
struct SharedStage {};

using StageCtx = fixy::concurrent::stage_context_t<fixy::BgDrainCtx, SharedStage>;

inline void int_pass(FakeConsumer<int>&&, FakeProducer<int>&&, StageCtx const&) noexcept {}
inline void int_again(FakeConsumer<int>&&, FakeProducer<int>&&, StageCtx const&) noexcept {}

}  // namespace

int main() {
    const fixy::BgDrainCtx ctx{::foundation::effects::testing::bg()};
    auto first = fixy::concurrent::mint_stage<&int_pass>(ctx, FakeConsumer<int>{}, FakeProducer<int>{});
    auto second = fixy::concurrent::mint_stage<&int_again>(ctx, FakeConsumer<int>{}, FakeProducer<int>{});
    auto refused = fixy::concurrent::mint_pipeline(ctx, std::move(first), std::move(second));
    static_cast<void>(refused);
    return 0;
}
