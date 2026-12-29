// Negative compile test.  This file must fail to compile.
//
// A named class could keep a View of its own array in a member, and the caller gives it
// to a run of a PoolHost with std::move.  The door moves no body, so the caller
// still has the object and reads the View after the run, when the frame of the
// body has ended.  So rule 11 of foundation/Closure.h refuses the member.  The rule
// reads only the types, so this body keeps an empty View.

#include <fixy/concurrent/PoolHost.h>
#include <foundation/core/Region.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;
using Numbers = rig::core::View<int const>;

struct KeepsNumbers {
    Numbers kept{};
    bool operator()(auto&) noexcept {
        kept = Numbers{};
        return true;
    }
};

int main() {
    rig::PoolCtx const ctx{rig::eff::testing::bg()};
    auto const host = ::fixy::concurrent::mint_pool_host<2, 1>(ctx, ::fixy::thread::ThreadOptions{}, rig::plan_of_two())
                          .expect("each seat starts");
    KeepsNumbers body{};
    static_cast<void>(host->run(ctx, std::move(body)));
    int sum = 0;
    for (int const number : body.kept)
        sum += number;
    return sum;
}
