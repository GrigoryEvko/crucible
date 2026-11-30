// A frame body of a holder calls the dispatch door, whose body reaches the
// holder through a member of a captured object and opens a second frame of it
// inside the first one, on the same thread.  The gate of the frame reads each
// member at each depth, so it refuses the frame body that captures the object.
#include <fixy/concurrent/Dispatch.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
namespace {
struct HolderBrand final {};
using Holder = ::foundation::core::Keyed<::foundation::core::FixedArray<int, 4>, HolderBrand>;
struct Route {
    Holder& holder;
};
struct Owner final {};
using DispatchCtx =
    ::foundation::effects::ExecCtx<::foundation::effects::ctx_cap::BrandedFg<Owner>, ::foundation::effects::Row<>>;
void bump_first(Holder& holder) noexcept {
    holder.with_mut([](auto run) noexcept {
        auto element = run.get_mut(0).expect("four elements");
        *element += 1;
    });
}
}  // namespace
int main() {
    DispatchCtx const ctx = ::foundation::effects::testing::foreground<Owner>();
    Holder holder{};
    Route const route{holder};
    holder.with_mut([&route, &ctx](auto run) noexcept {
        ::fixy::dispatch::run_dispatch(ctx, [route](DispatchCtx const&) noexcept { bump_first(route.holder); });
        static_cast<void>(run.size());
    });
    return holder.read(::foundation::core::index<0>());
}
