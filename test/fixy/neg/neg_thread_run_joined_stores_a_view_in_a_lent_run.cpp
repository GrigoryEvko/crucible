// Negative compile test.  This file must fail to compile.
//
// The body of run_joined owns the ViewMut of a run of the caller, and it could write
// a View of its own stack into an element.  The caller took its loan of the
// element before the call, so it would read the stack of a thread that ended.
// The closure check admits the body, because the run moves to one thread.  The
// store gate refuses it (the stores of a body of fixy/os/ThreadTasks.h).  The gate
// reads only the types, so this body writes an empty View.
//
// Expected diagnostic: the deleted overload of run_joined with the reason.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {
namespace fc = ::foundation::core;
namespace eff = ::foundation::effects;
using Numbers = fc::View<int const>;
// The run of the caller, whose elements can keep a View.
struct RunBrand final {};
using Run = fc::ViewMut<Numbers, RunBrand>;

[[maybe_unused]] int store_in_a_thread(Run&& run) noexcept {
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    auto const loan = run.get(0).expect("the run holds one element");
    auto body = [run = std::move(run)]() mutable noexcept {
        for (Numbers& numbers : run)
            numbers = Numbers{};
    };
    [[maybe_unused]] auto started = ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(body));
    for (int const number : *loan)
        return number;
    return 0;
}
}  // namespace

int main() { return 0; }
