// Negative compile test.  This file must fail to compile.
//
// The OwnerEnd of a work-stealing deque is the one writer of the bottom of
// its deque (the ends of fixy/concurrent/ChaseLevDeque.h).  A Ref of the end
// taken before a move of the end names the source of the move, and a push
// through it would be a second writer of bottom.  The end is linear, so its
// move ends each borrow of it, and the plugin refuses the use of the Ref.
//
// Expected diagnostic: the use reads a borrow of the end after its move.

#include <fixy/concurrent/ChaseLevDeque.h>
#include <foundation/Linear.h>
#include <foundation/core/Ref.h>

#include <cstdint>
#include <utility>

int main() {
    ::fixy::concurrent::ChaseLevDeque<std::uint64_t, 8> deque{};
    auto ends = ::fixy::concurrent::mint_chase_lev_ends(deque);
    auto const alias = ::foundation::core::to(ends.owner);
    auto moved = std::move(ends.owner);
    static_cast<void>(alias->push_bottom(1));
    ::foundation::linear::drop(std::move(moved));
    return 0;
}
