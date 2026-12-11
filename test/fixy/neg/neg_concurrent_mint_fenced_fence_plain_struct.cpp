// mint_fenced_fence takes a context.  A plain struct with no capability is no
// context, so it does not satisfy the constraint.

#include <fixy/concurrent/AsymmetricFence.h>

namespace {

struct NoContext {};

[[maybe_unused]] void attempt() { [[maybe_unused]] auto refused = fixy::concurrent::mint_fenced_fence(NoContext{}); }

}  // namespace

int main() { return 0; }
