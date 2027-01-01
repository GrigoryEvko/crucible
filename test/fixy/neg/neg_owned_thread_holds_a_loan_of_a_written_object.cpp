// Negative compile test.  This file must fail to compile.
//
// The body of an owned thread runs beside the code that starts it.  The Ref of a
// plain object of the process never dangles, but a long life does not prove that no
// thread writes.  Here the thread writes the word while the caller writes it too,
// which is a data race.  So the mint refuses the capture (rule 4 of
// foundation/Closure.h).
//
// Expected diagnostic: the text of the verdict, which names the capture and the two
// kinds of object whose loan passes.

#include <fixy/os/OwnedThread.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;
using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;

inline constinit int written_word = 0;

int main() {
    auto const loan = ::foundation::core::ref_of_static<^^written_word>();
    bool const has_started =
        ::fixy::thread::mint_owned_thread(StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                          [loan]() noexcept { *loan = 1; })
            .is_ok();
    *loan = 2;
    return has_started ? 0 : 1;
}
