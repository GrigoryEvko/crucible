// Bounded<10, 5, int> is the empty interval [10, 5].  The alias
// trampoline refuses it at instantiation, so the mistake surfaces once
// where the type is named instead of at every minted value.

#include <fixy/Ctx.h>
#include <fixy/Refined.h>

constexpr fixy::TestRunnerCtx kTest{foundation::effects::testing::test()};

int main() {
    fixy::Bounded<10, 5, int> refused =
        fixy::mint_refined_trusted<fixy::in_range<10, 5>>(fixy::mint_trusted_refinement_key(kTest), 7);
    return refused.value();
}
