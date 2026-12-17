// Negative-compile test. This file must fail to compile.
//
// The registry keys the live count of a claim by the stable identity of its
// tag (foundation/permissions/SingletonClaim.h).  A class with internal
// linkage prints one name in each translation unit, so two units would share
// one key for two tags.  So the mint refuses such a tag.
//
// Expected diagnostic: no mint_singleton_claim takes the tag, because the
// tag has no stable identity.

#include <foundation/permissions/SingletonClaim.h>

namespace {
struct Broker {};
}  // namespace

int main() { return ::foundation::permissions::mint_singleton_claim<Broker>().is_some() ? 0 : 1; }
