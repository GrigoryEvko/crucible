// Negative compile test.  This file must fail to compile.
//
// A body of run_beside holds by value a Ref of an atomic cell, and the cell holds
// a Ref of a plain object.  The body reads the object through both while the
// continuation writes it.  So the Ref of the cell is not SendableBeside, and rule
// 8 of foundation/Closure.h refuses the capture.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

namespace {

struct NumberBrand final {};
struct Number {
    using brand_type = NumberBrand;
    int value = 7;
};
using Loan = ::foundation::core::Ref<Number const, NumberBrand>;

}  // namespace

int main() {
    namespace eff = ::foundation::effects;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    Number number{};
    ::foundation::core::Atomic<::foundation::core::Option<Loan>> const cell{
        ::foundation::core::some(Loan{::foundation::core::to(number)})};
    auto const reader = ::foundation::core::to(cell);
    auto body = [reader]() noexcept {
        return reader->load_acquire().match([](Loan loaded) noexcept { return loaded->value; },
                                            []() noexcept { return 0; });
    };
    auto write = [&number]() noexcept { number.value = 8; };
    return ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(body), write).is_ok() ? 0 : 1;
}
