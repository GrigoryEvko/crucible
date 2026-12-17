// Negative-compile test. This file must fail to compile.
//
// A singleton claim names the one live holder of its tag
// (foundation/permissions/SingletonClaim.h).  A copy would be a second holder,
// and the end of each copy would free the tag.  So the claim does not copy.
//
// Expected diagnostic: the copy constructor of the claim is deleted, with its
// reason.

#include <foundation/permissions/SingletonClaim.h>

namespace neg_singleton_claim_copied {
struct Broker {};
}  // namespace neg_singleton_claim_copied

int main() {
    auto claim = ::foundation::permissions::mint_singleton_claim<neg_singleton_claim_copied::Broker>().expect(
        "the first claim of the tag");
    [[maybe_unused]] auto const copy = claim;
    return 0;
}
