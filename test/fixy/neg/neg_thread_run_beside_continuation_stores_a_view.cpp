// Negative compile test.  This file must fail to compile.
//
// The continuation of run_beside runs on the calling thread, but its frame ends
// before the call returns.  This one owns the ViewMut of a run of the caller and
// writes a View of its own stack into an element.  The caller took its loan of
// the element before the call, so it would read a frame that ended.  The store
// gate refuses the continuation, as it refuses a body (the stores of a body of
// fixy/os/ThreadTasks.h).
//
// Expected diagnostic: the deleted overload of run_beside with the reason.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Array.h>
#include <foundation/core/List.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {
namespace fc = ::foundation::core;
namespace eff = ::foundation::effects;
using Numbers = fc::View<int const>;
}  // namespace

int main() {
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    fc::FixedList<Numbers, 1> list{};
    static_cast<void>(list.append(Numbers{}).expect("the list has room"));
    auto framed = fc::with_mut(std::move(list), [&ctx](auto run) noexcept -> int {
        auto const loan = run.get(0).expect("the list holds one element");
        auto continuation = [run = std::move(run)]() mutable noexcept {
            fc::FixedArray<int, 4> const local{7, 7, 7, 7};
            for (Numbers& numbers : run)
                numbers = Numbers{local.view()};
        };
        [[maybe_unused]] auto started =
            ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, []() noexcept {}, std::move(continuation));
        for (int const number : *loan)
            return number;
        return 0;
    });
    return framed.at(fc::index<0>());
}
