// The body of a joined thread owns a box of a heap scope of its caller.  The end of
// the box on that thread would push the block of one heap into a bin of another one.
// The place of the box is not sendable, so the box is not, and the closure check of
// the thread door refuses the capture.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>

#include <fixy/Ctx.h>
#include <fixy/os/ThreadTasks.h>

int main() {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    return ::foundation::heap::mint_heap_scope(
        ::foundation::effects::testing::test().alloc, [&bg](auto& scope) noexcept {
            auto const values = ::fixy::thread::run_joined(
                bg, ::fixy::thread::ThreadOptions{},
                [box = ::foundation::core::mint_box<int>(scope.place(), 7)]() noexcept { return *box; });
            return values.is_ok() ? 0 : 1;
        });
}
