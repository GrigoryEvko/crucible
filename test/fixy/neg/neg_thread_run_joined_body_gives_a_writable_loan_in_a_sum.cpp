// Negative compile test.  This file must fail to compile.
//
// A sum with a payload that is a writable loan of an outer call is not Sendable,
// as the loan is not (foundation/Transfer.h).  So a body of the thread door
// gives no such sum back, although the loan in it outlives the join.  The body
// captures nothing, so only the rule of the value refuses it.
//
// Expected diagnostic: no candidate of run_joined, with a note on the values
// of the bodies.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <utility>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

int main() {
    namespace eff = ::foundation::effects;
    return ::foundation::core::with_bump_arena(
        eff::testing::test().alloc, Bytes{4096}, []<class Outer>(Outer&) noexcept -> int {
            using Loan = ::foundation::core::Ref<int, typename Outer::brand_type>;
            eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
            auto body = []() noexcept { return ::foundation::core::Option<Loan>{::foundation::core::none}; };
            [[maybe_unused]] auto started =
                ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(body));
            return 0;
        });
}
