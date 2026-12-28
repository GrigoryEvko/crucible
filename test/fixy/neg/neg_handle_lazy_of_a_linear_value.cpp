// Negative compile test.  This file must fail to compile.
//
// A Lazy lends its value and never gives it out, so no code can consume a linear value
// in it.  get_or_init refuses a gate of a linear type (HoldsNoLinearValue of
// foundation/Linear.h).

#include <fixy/Ctx.h>
#include <fixy/Qtt.h>
#include <fixy/handle/Once.h>

int main() {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    ::fixy::handle::Lazy<::fixy::Linear<int>> lazy{};
    static_cast<void>(lazy.get_or_init(test, []() noexcept { return ::fixy::mint_linear<int>(3); }));
    return 0;
}
