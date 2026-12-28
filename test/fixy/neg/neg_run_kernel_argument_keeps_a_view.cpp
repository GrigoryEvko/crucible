// A kernel gets no buffer that can keep a borrow of a local of the kernel or of its
// token.
//
// Violation: the argument is an object of the caller that holds a View, and the
// kernel writes a View of its own array through a second name of the argument.
//
// Expected diagnostic: KernelArgument of foundation/effects/Ctx.h refuses the
// argument, and it names LentArgument of foundation/core/CaptureStore.h.

#include <fixy/Ctx.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/os/FpControl.h>

namespace {
struct KernelBrand final {};
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    using Scope = ::foundation::os::FpScope<::foundation::core::kFpModeIeee>;
    return ::foundation::os::with_fp_scope<::foundation::core::kFpModeIeee>([](Scope const& scope) noexcept {
        auto const ctx = ::fixy::mint_kernel_context<KernelBrand>(scope);
        Holder outer{};
        ::fixy::run_kernel(
            ctx,
            [](auto const&, Holder& other) noexcept {
                ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
                Holder& second = other;
                second.note = local.view();
            },
            outer);
        return static_cast<int>(outer.note.size());
    });
}
