// A BuildMessage gives the address of its characters to the compiler alone, so
// a call of data() on a message of the run time stops the build.

#include <foundation/core/BuildText.h>

static char read_first(::foundation::core::BuildMessage const& message) { return *message.data(); }

int main() { return read_first(::foundation::core::BuildMessage{}); }
