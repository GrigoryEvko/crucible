// Negative compile test.  This file must fail to compile.
//
// The body of run_beside can read an object of the process through the Ref of
// ref_of_static, when no thread writes the object.  The object below is a static local
// behind a function, and the continuation writes it while the body reads it.  Its Ref
// from to() has a fresh brand, so the door refuses the body.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {

[[nodiscard]] int& held_limit() noexcept {
    static int limit = 5;
    return limit;
}

}  // namespace

int main() {
    namespace eff = ::foundation::effects;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    int const& read_limit = held_limit();
    auto body = [limit = ::foundation::core::to(read_limit)]() noexcept { return *limit; };
    auto continuation = []() noexcept { held_limit() = 6; };
    [[maybe_unused]] auto started =
        ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(body), continuation);
    return 0;
}
