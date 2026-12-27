// Negative compile test.  This file must fail to compile.
//
// A body of the thread door owns the ViewMut of a run of an outer call.  It puts
// a View of its own array into the element, and it gives the loan of the element
// back.  The loan outlives the join, so the rule of the value admits it, but the
// View in the element does not.  So the store check of the door refuses the body
// (the stores of a body of fixy/os/ThreadTasks.h).

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
using Numbers = core::View<int const>;
// The run of the caller, whose elements can keep a View.
struct RunBrand final {};
using Run = core::ViewMut<Numbers, RunBrand>;

[[maybe_unused]] int store_in_a_thread(Run&& run) noexcept {
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    auto body = [run = std::move(run)]() mutable noexcept {
        core::FixedArray<int, 4> const local{7, 7, 7, 7};
        for (Numbers& numbers : run)
            numbers = Numbers{local.view()};
        return run.get(0).expect("the list holds one element");
    };
    auto [loan] = ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(body))
                      .expect("the door starts one thread");
    for (int const number : *loan)
        return number;
    return 0;
}
}  // namespace

int main() { return 0; }
