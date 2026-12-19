// A park on a word flushes the outbox of the heap of the thread first, and
// that flush takes the allocation capability.  So park_unless refuses a
// context that may use the futex and owns no Alloc.
//
// The context and the word are taken by reference, so nothing here has to
// build one.

#include <fixy/concurrent/ParkWord.h>

namespace eff = foundation::effects;

namespace {

using NoAllocCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

[[maybe_unused]] void attempt(NoAllocCtx const& ctx, fixy::concurrent::ParkWord const& word) {
    [[maybe_unused]] fixy::concurrent::ParkEnd const end = word.park_unless(ctx, []() noexcept { return true; });
}

}  // namespace

int main() { return 0; }
