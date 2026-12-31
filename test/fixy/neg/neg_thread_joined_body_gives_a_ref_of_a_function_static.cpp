// Negative compile test.  This file must fail to compile.
//
// A body of run_joined can give a loan of an object of the process back, which
// ref_of_static proves.  The object below is a static local behind a function.  Its Ref
// from to() has a fresh brand, which tells nothing about the end of the object, so the
// door refuses the body.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {

[[nodiscard]] int const& held_limit() noexcept {
    static int const limit = 5;
    return limit;
}

}  // namespace

int main() {
    namespace eff = ::foundation::effects;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    auto body = []() noexcept { return ::foundation::core::to(held_limit()); };
    [[maybe_unused]] auto given = ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(body));
    return 0;
}
