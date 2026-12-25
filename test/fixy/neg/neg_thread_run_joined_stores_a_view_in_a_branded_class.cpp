// Negative compile test.  This file must fail to compile.
//
// A class of the caller names the scope brand of an arena frame and holds a View.
// The body of run_joined stores a View of its own array there, and the stack of
// its thread ends before the call returns.  The brand proves nothing on a class
// outside the base, so the store gate reads the members of the class (the walk
// of foundation/core/CaptureStore.h).

#include <fixy/Ctx.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Array.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>

namespace {

namespace fc = ::foundation::core;
using Bytes = fc::Quantity<fc::unit::Byte, std::size_t>;

template <class Scope>
struct Keeper {
    fc::View<int const> note{};
};

}  // namespace

int main() {
    return fc::with_bump_arena(
        ::foundation::effects::testing::test().alloc, Bytes{4096}, []<class Arena>(Arena& /*arena*/) noexcept -> int {
            Keeper<typename Arena::brand_type> kept{};
            ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
            static_cast<void>(::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, [&kept]() noexcept {
                fc::FixedArray<int, 4> const local{7, 7, 7, 7};
                auto& target = kept;
                target.note = local.view();
            }));
            for (int const number : kept.note)
                return number;
            return 0;
        });
}
