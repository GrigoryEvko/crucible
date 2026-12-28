// Negative-compile test.  This file must fail to compile.
//
// The digest of a key is a View of the bytes in the key.  A temporary key ends at
// the end of the full expression, so the View would name ended storage.  The
// getter takes only a named key.

#include <crucible/cipher/FederationProtocol.h>

int main() {
    auto const digest = crucible::cipher::federation::FederationKey{}.digest();
    return digest.size() == 0 ? 1 : 0;
}
