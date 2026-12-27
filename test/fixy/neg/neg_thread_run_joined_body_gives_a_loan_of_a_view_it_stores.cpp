// Negative compile test.  This file must fail to compile.
//
// A body of the thread door owns the ViewMut of a list of an outer call.  It puts
// a View of its own array into the element, and it gives the loan of the element
// back.  The loan outlives the join, so the rule of the value admits it, but the
// View in the element does not.  So the store check of the door refuses the body
// (the stores of a body of fixy/os/ThreadTasks.h).

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/List.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace core = ::foundation::core;
    namespace eff = ::foundation::effects;
    using Numbers = core::View<int const>;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    core::FixedList<Numbers, 1> list{};
    static_cast<void>(list.append(Numbers{}).expect("the list has room"));
    auto framed = core::with_mut(std::move(list), [&ctx](auto run) noexcept -> int {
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
    });
    return framed.at(core::index<0>());
}
