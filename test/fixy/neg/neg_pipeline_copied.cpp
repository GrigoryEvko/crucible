// Negative compile test.  This file must fail to compile.
//
// A pipeline holds move-only stages, so a copy would duplicate every
// linear token they hold.  The copy constructor is deleted with that
// reason, and the compiler repeats it.

#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>

#include <utility>

namespace {

// The two stages chain, so their handles name one channel.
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

constexpr fixy::concurrent::keeps_cpus_of_starter kNoMask{"a foreground stage sets no mask"};
[[= kNoMask]] inline void pass_through(FakeConsumer<int>&&, FakeProducer<int>&&) noexcept {}

}  // namespace

int main() {
    fixy::HotFgCtx ctx = ::foundation::effects::testing::foreground();
    auto first = fixy::concurrent::mint_stage<&pass_through>(ctx, FakeConsumer<int>{}, FakeProducer<int>{});
    auto second = fixy::concurrent::mint_stage<&pass_through>(ctx, FakeConsumer<int>{}, FakeProducer<int>{});
    const fixy::BgDrainCtx coordinator{::foundation::effects::testing::bg()};
    auto pipeline = fixy::concurrent::mint_pipeline(coordinator, std::move(first), std::move(second));

    auto twin = pipeline;
    (void)twin;
    return 0;
}
