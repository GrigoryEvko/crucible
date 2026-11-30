// The input handle of a stage holds a reference to a holder of the caller,
// and the stage opens a frame of the holder on the thread of the stage.  A
// second stage could write the same holder at the same time.  The stage asks
// that each parameter of the body moves to another thread, and a class that
// holds a reference to a holder that is not const does not.
#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>
#include <cstddef>
#include <utility>
namespace {
namespace cc = ::fixy::concurrent;
struct HolderBrand final {};
using Holder = ::foundation::core::Keyed<::foundation::core::FixedArray<int, 4>, HolderBrand>;
struct IntChannel {};
struct Consumer {
    using channel_type = IntChannel;
    static constexpr std::size_t per_call_working_set = 64;
    static constexpr std::size_t channel_capacity = 0;
    Holder& holder;
    [[nodiscard]] ::foundation::core::Option<int> try_pop() noexcept {
        return ::foundation::core::Option<int>::some(1);
    }
};
struct Producer {
    using channel_type = IntChannel;
    [[maybe_unused]] static constexpr std::size_t per_call_working_set = 64;
    [[maybe_unused]] static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
};
void writing_stage(Consumer&& in, Producer&&) noexcept {
    in.holder.with_mut([](auto run) noexcept {
        auto element = run.get_mut(0).expect("four elements");
        *element += 1;
    });
}
}  // namespace
int main() {
    ::fixy::HotFgCtx ctx = ::foundation::effects::testing::foreground();
    ::fixy::BgDrainCtx const coordinator{::foundation::effects::testing::bg()};
    Holder holder{};
    auto stage = cc::mint_stage<&writing_stage>(ctx, Consumer{holder}, Producer{});
    auto pipeline = cc::mint_pipeline(coordinator, std::move(stage));
    std::move(pipeline).run(coordinator);
    return holder.read(::foundation::core::index<0>());
}
