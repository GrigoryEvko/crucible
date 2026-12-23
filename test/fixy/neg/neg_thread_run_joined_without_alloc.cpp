// Negative compile test.  This file must fail to compile.
//
// The join of a thread posts the open envelopes of the heap of the caller before
// it sleeps, and a post is an allocation door.  A context that owns Bg and no
// Alloc can start no thread, because it could not join it.

#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <utility>

int main() {
    namespace eff = ::foundation::effects;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>> const ctx{eff::testing::bg()};
    auto body = []() noexcept {};
    [[maybe_unused]] auto started = ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(body));
    return 0;
}
