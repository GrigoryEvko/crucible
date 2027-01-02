// Negative-compile test.  This file must fail to compile.
//
// The result of the body of with_external_blocks leaves the scope, and a block can
// end after it.  So the result holds no View of a block.

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::HeldRegions held{test.alloc};
    crucible::CrucibleContext ctx{test.alloc, held, crucible::ReplayUse::compute};
    auto given = ctx.with_kernels([](crucible::KernelScope& kernels) noexcept {
        crucible::ComparedTensors const compared = crucible::mint_compared_tensors(kernels);
        auto const read_input = [&compared](crucible::CompiledScope& scoped) noexcept {
            return scoped.input_view<float>(crucible::InputPosition{0},
                                            scoped.backed_view().expect("the pool is backed"), compared);
        };
        auto kept = kernels.compiled().with_external_blocks(crucible::ExternalBlocks{}, read_input);
        static_cast<void>(kept);
    });
    static_cast<void>(given);
    return 0;
}
