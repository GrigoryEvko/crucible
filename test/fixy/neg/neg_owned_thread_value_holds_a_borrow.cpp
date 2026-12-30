// Negative compile test.  This file must fail to compile.
//
// The body of an owned thread runs past the frame that started it, and its own
// frame ends before the join.  So the value of the body holds no borrow.  This
// body gives a View of an array of its own, which would dangle after the join.
//
// Expected diagnostic: no candidate of mint_owned_thread, with a note that the
// value holds a borrow.

#include <fixy/os/OwnedThread.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

int main() {
    namespace core = ::foundation::core;
    namespace eff = ::foundation::effects;
    using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    static core::FixedArray<int, 4> const numbers{1, 2, 3, 4};
    [[maybe_unused]] auto started =
        ::fixy::thread::mint_owned_thread(StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                          []() noexcept -> core::View<int const> { return numbers.view(); });
    return 0;
}
