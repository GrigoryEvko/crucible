// The handle of a stage holds a reference to const of a holder of the caller,
// and the stage reads the holder.  One body of run_joined owns the pipeline of
// that stage, and a second body writes the holder on another thread at the
// same time.  The closure check of run_joined refuses the second body: its
// reference to the holder is not const, and two bodies run at the same time.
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
    ::fixy::BgDrainCtx const coordinator{::foundation::effects::testing::bg()};
    Holder holder{};
    // The reader mints its pipeline on its own thread, from the foreground
    // context of that thread, and its stage reads the holder.
    auto reader = [&holder = std::as_const(holder)](auto const& run_ctx) noexcept {
        ::fixy::HotFgCtx const ctx = ::foundation::effects::testing::foreground();
        auto pipeline = cc::mint_pipeline(run_ctx, cc::mint_stage<&reading_stage>(ctx, Consumer{holder}, Producer{}));
        static_cast<void>(std::move(pipeline).run(run_ctx).is_ok());
    };
    auto writer = [&holder]() noexcept { bump_first(holder); };
    static_cast<void>(
        ::fixy::thread::run_joined(coordinator, ::fixy::thread::ThreadOptions{}, std::move(reader), std::move(writer))
            .is_ok());
    return holder.read(::foundation::core::index<0>());
}
