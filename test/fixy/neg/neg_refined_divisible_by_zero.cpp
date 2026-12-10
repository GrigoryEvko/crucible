// DivisibleBy<0> would compute `x % 0`.  The predicate's own
// static_assert refuses the divisor when the type is named, so the
// trusted mint below never has to run.

#include <fixy/Ctx.h>
#include <fixy/Refined.h>

constexpr fixy::TestRunnerCtx kTest{foundation::effects::testing::test()};

int main() {
    fixy::DivisibleByN<0, int> refused =
        fixy::mint_refined_trusted<fixy::divisible_by<0>>(fixy::mint_trusted_refinement_key(kTest), 0);
    return refused.value();
}
