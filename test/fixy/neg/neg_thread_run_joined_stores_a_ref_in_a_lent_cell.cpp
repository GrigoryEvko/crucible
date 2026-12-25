// Negative compile test.  This file must fail to compile.
//
// The body of run_joined holds a loan of const of a mailbox of the caller, and
// it stores a Ref of its own local into the atomic cell of the mailbox.  The
// loan reads alone, but two threads can write an Atomic, so the closure check
// admits it.  The caller would read the stack of a thread that ended, so the
// store gate refuses the body (the stores of a body of fixy/os/ThreadTasks.h).
//
// Expected diagnostic: the deleted overload of run_joined with the reason.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <utility>

namespace {
namespace fc = ::foundation::core;
namespace eff = ::foundation::effects;
struct NumberBrand final {};
struct Number {
    using brand_type = NumberBrand;
    int value = 7;
};
using Loan = fc::Ref<Number const, NumberBrand>;
using Slot = fc::Option<Loan>;
struct Mailbox {
    mutable fc::Atomic<Slot> cell{Slot{fc::none}};
};
}  // namespace

int main() {
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    auto boxes = fc::mint_heap_array_with<Mailbox>(eff::testing::test().alloc, fc::HeapCount<Mailbox>::constant<1>(),
                                                   [](std::size_t) noexcept { return Mailbox{}; });
    auto framed = fc::with_mut(std::move(boxes), [&ctx](auto run) noexcept -> int {
        auto const loan = run.get(0).expect("the array holds one mailbox");
        auto body = [loan]() noexcept {
            Number const local{};
            loan->cell.store_release(fc::some(fc::to(local)));
        };
        [[maybe_unused]] auto started =
            ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(body));
        Slot const kept = loan->cell.load_acquire();
        return kept.match([](Loan const& number) noexcept { return number->value; }, []() noexcept { return 0; });
    });
    return framed.at(fc::index<0>());
}
