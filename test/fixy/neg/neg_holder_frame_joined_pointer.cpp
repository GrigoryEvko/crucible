// A frame body of a holder starts a joined thread whose body reaches the
// holder through a pointer and opens a second frame of it, while the first
// frame is open on the caller.  The gate of the frame follows the pointer, so
// it refuses the frame body that captures it.
#include <fixy/Ctx.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>
#include <utility>
namespace {
struct HolderBrand final {};
using Holder = ::foundation::core::Keyed<::foundation::core::FixedArray<int, 4>, HolderBrand>;
void bump_first(Holder& holder) noexcept {
    holder.with_mut([](auto run) noexcept {
        auto element = run.get_mut(0).expect("four elements");
        *element += 1;
    });
}
}  // namespace
int main() {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    Holder holder{};
    Holder* const address = &holder;
    holder.with_mut([address, &ctx](auto run) noexcept {
        auto body = [address]() noexcept { bump_first(*address); };
        static_cast<void>(::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(body)).is_ok());
        static_cast<void>(run.size());
    });
    return holder.read(::foundation::core::index<0>());
}
