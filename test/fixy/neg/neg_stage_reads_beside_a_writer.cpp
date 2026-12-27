// The handle of a stage holds a reference to const of a holder of the caller,
// and the stage reads the holder.  A body of run_beside owns the pipeline of
// that stage, and the continuation writes the holder on the caller at the same
// time.  The pipeline refers to an object of the frame that is not
// Synchronized, so the closure check of run_beside refuses the body.
#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/os/ThreadTasks.h>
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
    Holder const& holder;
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
    static_cast<void>(in.holder.read(::foundation::core::index<0>()));
}
void bump_first(Holder& holder) noexcept {
    holder.with_mut([](auto run) noexcept {
        auto element = run.get_mut(0).expect("four elements");
        *element += 1;
    });
}
}  // namespace
int main() {
    ::fixy::HotFgCtx ctx = ::foundation::effects::testing::foreground();
    ::fixy::BgDrainCtx const coordinator{::foundation::effects::testing::bg()};
    Holder holder{};
    auto stage = cc::mint_stage<&reading_stage>(ctx, Consumer{holder}, Producer{});
    auto pipeline = cc::mint_pipeline(coordinator, std::move(stage));
    auto body = [pipeline = std::move(pipeline)](auto const& run_ctx) mutable noexcept {
        static_cast<void>(std::move(pipeline).run(run_ctx).is_ok());
    };
    static_cast<void>(
        ::fixy::thread::run_beside(coordinator, ::fixy::thread::ThreadOptions{}, std::move(body), [&holder] noexcept {
            bump_first(holder);
        }).is_ok());
    return holder.read(::foundation::core::index<0>());
}
