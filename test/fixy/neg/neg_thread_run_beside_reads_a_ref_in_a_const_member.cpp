// Negative compile test.  This file must fail to compile.
//
// A body of run_beside reads a plain object of its caller through a Ref in a
// const member of a class, while the continuation writes the object.  No write
// reaches the const member, but the Ref names an object that two threads cannot
// write, so rule 8 of foundation/Closure.h refuses the capture.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

namespace {

struct NumberBrand final {};
struct Number {
    using brand_type = NumberBrand;
    int value = 7;
};
struct Holder {
    ::foundation::core::Ref<Number const, NumberBrand> const number;
};

}  // namespace

int main() {
    namespace eff = ::foundation::effects;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    Number number{};
    Holder const holder{::foundation::core::to(number)};
    auto body = [&holder]() noexcept { return holder.number->value; };
    auto write = [&number]() noexcept { number.value = 8; };
    return ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(body), write).is_ok() ? 0 : 1;
}
