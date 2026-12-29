// Negative compile test.  This file must fail to compile.
//
// A named lambda that is mutable could keep a View of its own array in a capture.  A
// second run of the same lambda on the host reads the View, when the frame of the
// first run has ended.  So rule 11 of foundation/Closure.h reads the captures of a
// lambda that the caller keeps as writable.  The rule reads only the types, so this
// lambda keeps an empty View.

#include <fixy/concurrent/PoolHost.h>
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
        kept = Numbers{};
        return sum;
    };
    int const first = host->run(ctx, body);
    return first + host->run(ctx, body);
}
