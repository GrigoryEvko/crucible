// A frame body of a holder starts a joined thread whose body borrows the
// holder by reference and opens a second frame of it, while the first frame
// is open on the caller.  The gate of the frame refuses a body that reaches
// the holder, so the frame body cannot build the joined body.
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
    holder.with_mut([&holder, &ctx](auto run) noexcept {
        auto body = [&holder]() noexcept { bump_first(holder); };
        static_cast<void>(::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(body)).is_ok());
        static_cast<void>(run.size());
    });
    return holder.read(::foundation::core::index<0>());
}
