// A caller gives a named output to cuts() of a grain loop.  The loop is the
// one writer of each cut output, so the output moves into the call, and a
// named output binds to the deleted twin of cuts() (design note 7 of
// fixy/concurrent/Spawn.h).

#include "../parallel_loop_rig.h"

#include <foundation/core/Region.h>

#include <utility>

namespace rig = ::parallel_loop_rig;

int main() {
    ::fixy::HeapArray<rig::Word> items = rig::make_items();
    items = ::fixy::with_mut(std::move(items), [](auto out) noexcept {
        auto outputs = ::fixy::spawn::cuts(out);
        static_cast<void>(outputs);
    });
    return 0;
}
