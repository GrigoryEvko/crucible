// Negative compile test.  This file must fail to compile.
//
// Running a pipeline moves each stage into its own thread, so run is
// rvalue-qualified and an lvalue pipeline cannot be run in place.

#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>

#include <utility>

namespace {

template <typename T>
struct FakeConsumer {
    [[nodiscard]] ::foundation::core::Option<T> try_pop() noexcept { return {}; }
};

template <typename T>
struct FakeProducer {
    [[nodiscard]] bool try_push(T const&) noexcept { return false; }
};

constexpr fixy::concurrent::keeps_cpus_of_starter kNoMask{"a foreground stage sets no mask"};
[[= kNoMask]] inline void pass_through(FakeConsumer<int>&&, FakeProducer<int>&&) noexcept {}

}  // namespace

int main() {
    fixy::HotFgCtx ctx = ::foundation::effects::testing::foreground();
    auto stage = fixy::concurrent::mint_stage<&pass_through>(ctx, FakeConsumer<int>{}, FakeProducer<int>{});
    const fixy::BgDrainCtx coordinator{::foundation::effects::testing::bg()};
    auto pipeline = fixy::concurrent::mint_pipeline(coordinator, std::move(stage));

    static_cast<void>(pipeline.run(coordinator).is_ok());
    return 0;
}
