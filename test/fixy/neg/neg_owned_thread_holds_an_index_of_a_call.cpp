// Negative compile test.  This file must fail to compile.
//
// The body of an owned thread runs past the end of the call that starts it.  So
// the mint refuses a body that holds an index of a branded view: the brand of the
// index names the call of the scope, and that call can end before the body
// (rule 4 of foundation/Closure.h).
//
// Expected diagnostic: the text of the verdict, which names the capture and the
// brand of the call.

#include <fixy/os/OwnedThread.h>
#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;
using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    bool const has_started = ::foundation::core::mint_branded_scope(values.view(), [](auto view) noexcept {
        auto const position = view.index(1).expect("the view holds four elements");
        return ::fixy::thread::mint_owned_thread(StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                 [position]() noexcept { static_cast<void>(position.raw()); })
            .is_ok();
    });
    return has_started ? 0 : 1;
}
