// Negative compile test.  This file must fail to compile.
//
// The body of run_beside could store a Ref of its own local into an atomic cell of
// the caller.  Two threads can write the cell and the object of the Ref, so the
// closure check admits the capture.  The caller would read the stack of a thread
// that ended, so the store gate refuses the body (the stores of a body of
// fixy/os/ThreadTasks.h).  The gate reads only the types, so this body stores no
// Ref.
//
// Expected diagnostic: the deleted overload of run_beside with the reason.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

#include <utility>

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
    auto body = [&cell]() noexcept { cell.store_release(fc::none); };
    [[maybe_unused]] auto started =
        ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(body), []() noexcept {});
    Slot const kept = cell.load_acquire();
    return kept.match([](Loan const& number) noexcept { return number->value.load_acquire(); },
                      []() noexcept { return 0; });
}
