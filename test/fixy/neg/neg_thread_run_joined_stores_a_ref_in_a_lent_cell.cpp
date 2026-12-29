// Negative compile test.  This file must fail to compile.
//
// The body of run_joined holds a loan of const of a mailbox of the caller, and
// it could store a Ref of its own local into the atomic cell of the mailbox.  The
// loan reads alone, but two threads can write an Atomic, so the closure check
// admits it.  The caller would read the stack of a thread that ended, so the
// store gate refuses the body (the stores of a body of fixy/os/ThreadTasks.h).  The
// gate reads only the types, so this body stores no Ref.
//
// Expected diagnostic: the deleted overload of run_joined with the reason.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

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
// The run of the caller, whose mailboxes can keep a Ref.
struct RunBrand final {};
using Run = fc::ViewMut<Mailbox, RunBrand>;

[[maybe_unused]] int store_in_a_thread(Run&& run) noexcept {
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    auto const loan = run.get(0).expect("the run holds one mailbox");
    auto body = [loan]() noexcept { loan->cell.store_release(Slot{fc::none}); };
    [[maybe_unused]] auto started = ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(body));
    Slot const kept = loan->cell.load_acquire();
    return kept.match([](Loan const& number) noexcept { return number->value; }, []() noexcept { return 0; });
}
}  // namespace

int main() { return 0; }
