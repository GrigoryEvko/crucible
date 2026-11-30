// A frame body of a holder of static storage duration starts a joined thread
// whose body names the holder with no capture and opens a second frame of it,
// while the first frame is open on the caller.  No capture reaches the holder,
// so the gate of the frame reads nothing.  The plugin refuses an object of
// static storage duration that reaches a loan key through a path that is not
// const.
#include <fixy/Ctx.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>
#include <utility>
namespace {
struct HolderBrand final {};
using Holder = ::foundation::core::Keyed<::foundation::core::FixedArray<int, 4>, HolderBrand>;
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
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    kept_holder().with_mut([&ctx](auto run) noexcept {
        auto body = []() noexcept { bump_first(kept_holder()); };
        static_cast<void>(::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(body)).is_ok());
        static_cast<void>(run.size());
    });
    return kept_holder().read(::foundation::core::index<0>());
}
