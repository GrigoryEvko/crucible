// mint_counter_trap refuses a value that is no context, so no caller sets a trap
// with a token of its own.

#include <fixy/os/CounterTrap.h>

namespace {

struct Token {};

[[maybe_unused]] void attempt(Token const& token) {
    [[maybe_unused]] auto refused = fixy::counter::mint_counter_trap(token);
}

}  // namespace

int main() { return 0; }
