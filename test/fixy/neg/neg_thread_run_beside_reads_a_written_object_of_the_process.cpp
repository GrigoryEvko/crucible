// Negative compile test.  This file must fail to compile.
//
// An object of the process lives longer than each thread, but its life does not tell who
// writes it.  The continuation below writes the int while the body reads it through the
// Ref of ref_of_static.  The target of that Ref is not const, and two threads cannot
// write an int, so the door refuses the body.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {

constinit int limit_of_process = 5;

}  // namespace

int main() {
    namespace eff = ::foundation::effects;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    auto body = [limit = ::foundation::core::ref_of_static<^^limit_of_process>()]() noexcept { return *limit; };
    auto continuation = []() noexcept { limit_of_process = 6; };
    [[maybe_unused]] auto started =
        ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(body), continuation);
    return 0;
}
