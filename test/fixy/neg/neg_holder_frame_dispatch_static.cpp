// A frame body of a holder of static storage duration calls the dispatch door,
// whose body names the holder with no capture and opens a second frame of it
// inside the first one, on the same thread.  No capture reaches the holder, so
// the gate of the frame reads nothing.  The plugin refuses an object of static
// storage duration that reaches a loan key through a path that is not const.
#include <fixy/concurrent/Dispatch.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
namespace {
struct HolderBrand final {};
using Holder = ::foundation::core::Keyed<::foundation::core::FixedArray<int, 4>, HolderBrand>;
struct Owner final {};
using DispatchCtx =
    ::foundation::effects::ExecCtx<::foundation::effects::ctx_cap::BrandedFg<Owner>, ::foundation::effects::Row<>>;
Holder& kept_holder() noexcept {
    static Holder kept{};
    return kept;
}
void bump_first(Holder& holder) noexcept {
    holder.with_mut([](auto run) noexcept {
        auto element = run.get_mut(0).expect("four elements");
        *element += 1;
    });
}
}  // namespace
int main() {
    DispatchCtx const ctx = ::foundation::effects::testing::foreground<Owner>();
    kept_holder().with_mut([&ctx](auto run) noexcept {
        ::fixy::dispatch::run_dispatch(ctx, [](DispatchCtx const&) noexcept { bump_first(kept_holder()); });
        static_cast<void>(run.size());
    });
    return kept_holder().read(::foundation::core::index<0>());
}
