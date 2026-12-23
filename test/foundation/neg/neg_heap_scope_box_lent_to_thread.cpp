// The body of a joined thread names a box of a heap scope of its caller by a
// reference, and moves the box into its own frame.  The box would then end on that
// thread.  The place of the box is not shareable and not sendable, so the closure
// check of the thread door refuses the reference too.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>

#include <fixy/Ctx.h>
#include <fixy/os/ThreadTasks.h>

#include <utility>

int main() {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    return ::foundation::heap::mint_heap_scope(
        ::foundation::effects::testing::test().alloc, [&bg](auto& scope) noexcept {
            auto box = ::foundation::core::mint_box<int>(scope.place(), 7);
            auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [&box]() noexcept {
                auto const taken = std::move(box);
                return *taken;
            });
            return values.is_ok() ? 0 : 1;
        });
}
