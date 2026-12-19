// The key of a held take takes a context that owns Test.  A call with no
// context does not compile, and no other door makes the key.

#include <fixy/concurrent/HugePageBroker.h>

[[maybe_unused]] static void hold() { [[maybe_unused]] auto refused = ::fixy::concurrent::mint_held_take_key(); }

int main() { return 0; }
