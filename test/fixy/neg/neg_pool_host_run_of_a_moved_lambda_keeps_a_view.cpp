// Negative compile test.  This file must fail to compile.
//
// A named lambda that is mutable keeps a View of its own array in a capture, and
// the caller gives it to each run of a PoolHost with std::move.  The door moves no
// body, so the second run reads the View of the first one, whose frame has ended.
// So rule 11 of foundation/Closure.h refuses the capture.

#include <fixy/concurrent/PoolHost.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    using Numbers = rig::core::View<int const>;
    rig::PoolCtx const ctx{rig::eff::testing::bg()};
    auto const host = ::fixy::concurrent::mint_pool_host<2, 1>(ctx, ::fixy::thread::ThreadOptions{}, rig::plan_of_two())
                          .expect("each seat starts");
    auto body = [kept = Numbers{}](auto&) mutable noexcept {
        int sum = 0;
        for (int const number : kept)
            sum += number;
        rig::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        Numbers& target = kept;
        target = local.view();
        return sum;
    };
    int const first = host->run(ctx, std::move(body));
    return first + host->run(ctx, std::move(body));
}
