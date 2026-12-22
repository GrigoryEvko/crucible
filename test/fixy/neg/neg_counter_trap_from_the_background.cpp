// mint_counter_trap refuses the context of a background thread, which does not
// own Test.  Under a trap each wait of the base that reads the counter gets a
// signal, so only a test sets one.

#include <fixy/Ctx.h>
#include <fixy/os/CounterTrap.h>

namespace {

[[maybe_unused]] void attempt(fixy::BgLoadCtx const& ctx) {
    [[maybe_unused]] auto refused = fixy::counter::mint_counter_trap(ctx);
}

}  // namespace

int main() { return 0; }
