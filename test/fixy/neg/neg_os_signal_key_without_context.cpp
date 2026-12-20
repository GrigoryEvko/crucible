// The key of the signal door comes only from the test door, and the test door
// takes a context that owns Test, so a call with no context does not compile.

#include <fixy/os/SignalTesting.h>

[[maybe_unused]] static void take_key() { [[maybe_unused]] auto refused = ::fixy::signal::mint_test_signal_key(); }

int main() { return 0; }
