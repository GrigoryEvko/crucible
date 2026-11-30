// A Secret clears its payload after a move and at its end, so it holds only
// a payload that it can clear: a trivially copyable value, or a class that
// states a clear door.  A payload with an owner member and no clear door
// would leave the bytes of the secret in a dead object, so a Secret of it
// does not compile.

#include <fixy/Core.h>
#include <fixy/Secret.h>

namespace {

struct KeyRing {
    ::fixy::Box<int> owned;
};

}  // namespace

int main() { return sizeof(fixy::Secret<KeyRing>) > 0 ? 0 : 1; }
