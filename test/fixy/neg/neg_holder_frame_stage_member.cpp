// A frame body of a holder runs a pipeline whose stage reaches the holder
// through a member of a captured object and reads it, while the first frame
// writes it on the caller.  The gate of the frame reads each member at each
// depth, so it refuses the frame body that captures the object.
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
struct Route {
    Holder const& holder;
};
struct IntChannel {};
struct Consumer {
    using channel_type = IntChannel;
    static constexpr std::size_t per_call_working_set = 64;
    static constexpr std::size_t channel_capacity = 0;
    Route route;
    [[nodiscard]] ::foundation::core::Option<int> try_pop() noexcept {
        return ::foundation::core::Option<int>::some(1);
    }
};
struct Producer {
    using channel_type = IntChannel;
    static constexpr std::size_t per_call_working_set = 64;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
};
constexpr cc::keeps_cpus_of_starter kNoMask{"a foreground stage sets no mask"};
[[= kNoMask]] void reading_stage(Consumer&& in, Producer&&) noexcept {
    static_cast<void>(in.route.holder.read(::foundation::core::index<0>()));
}
void run_reading_stage(Route const& route) noexcept {
    ::fixy::HotFgCtx ctx = ::foundation::effects::testing::foreground();
    ::fixy::BgDrainCtx const coordinator{::foundation::effects::testing::bg()};
    auto stage = cc::mint_stage<&reading_stage>(ctx, Consumer{route}, Producer{});
    auto pipeline = cc::mint_pipeline(coordinator, std::move(stage));
    static_cast<void>(std::move(pipeline).run(coordinator).is_ok());
}
}  // namespace
int main() {
    Holder holder{};
    Route const route{holder};
    holder.with_mut([&route](auto run) noexcept {
        run_reading_stage(route);
        static_cast<void>(run.size());
    });
    return holder.read(::foundation::core::index<0>());
}
