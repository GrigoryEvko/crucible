// Negative compile test.  This file must fail to compile.
//
// The body of run_worker_pool stores a Ref of its own local into an atomic cell
// of the caller.  The body is const, but a const closure still writes the object
// that it captures by reference.  The frame of the body ends before the call
// returns, so the caller would read a local that has ended.  The pool runs the
// body in the continuation of run_beside_each, whose store gate refuses it.

#include <fixy/Core.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

namespace {

namespace eff = ::foundation::effects;
namespace fc = ::foundation::core;
namespace cc = ::fixy::concurrent;

using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using Worker = cc::PoolWorker<2, 0>;

struct NumberBrand final {};
struct Number {
    using brand_type = NumberBrand;
    int value = 7;
};
using Loan = fc::Ref<Number const, NumberBrand>;
using Slot = fc::Option<Loan>;
using Cell = fc::Atomic<Slot>;

}  // namespace

int main() {
    Cell cell{Slot{fc::none}};
    bool const has_run = cc::run_worker_pool<2>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                cc::WorkerPlan<2>::flat(cc::WorkerCount{2}),
                                                [&cell](Worker&) noexcept {
                                                    Number const local{};
                                                    Cell& target = cell;
                                                    target.store_release(fc::some(fc::to(local)));
                                                    return true;
                                                })
                             .is_ok();
    Slot const kept = cell.load_acquire();
    return has_run ? kept.match([](Loan const& number) noexcept { return number->value; }, []() noexcept { return 0; })
                   : 1;
}
