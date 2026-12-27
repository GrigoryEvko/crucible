// Negative compile test.  This file must fail to compile.
//
// Each thread of run_beside_each stores a Ref of its own local into one atomic
// cell of the caller.  Two threads can write the cell and the object of the Ref,
// so no race rule refuses the capture.  The caller would read the stack of a
// thread that ended, so rule 11 of foundation/Closure.h refuses it.
//
// Expected diagnostic: the closure check of the body names the capture.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

namespace {
namespace fc = ::foundation::core;
namespace eff = ::foundation::effects;
struct NumberBrand final {};
struct Number {
    using brand_type = NumberBrand;
    fc::Atomic<int> value{7};
};
using Loan = fc::Ref<Number const, NumberBrand>;
using Slot = fc::Option<Loan>;
using Cell = fc::Atomic<Slot>;
}  // namespace

int main() {
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    Cell cell{Slot{fc::none}};
    auto body = [&cell](::fixy::thread::BesideIndex /*index*/) noexcept {
        Number const local{};
        Cell& target = cell;
        target.store_release(fc::some(fc::to(local)));
    };
    [[maybe_unused]] auto started = ::fixy::thread::run_beside_each(
        ctx, ::fixy::thread::ThreadOptions{}, ::fixy::thread::BesideCount<2>::check(2).expect("2 is at most 2"), body,
        []() noexcept {});
    Slot const kept = cell.load_acquire();
    return kept.match([](Loan const& number) noexcept { return number->value.load_acquire(); },
                      []() noexcept { return 0; });
}
