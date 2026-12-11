// mint_fenced_fence takes a context.  A value that is no context, such as a
// number, does not satisfy its constraint.

#include <fixy/concurrent/AsymmetricFence.h>

namespace {

[[maybe_unused]] void attempt() { [[maybe_unused]] auto refused = fixy::concurrent::mint_fenced_fence(42); }

}  // namespace

int main() { return 0; }
