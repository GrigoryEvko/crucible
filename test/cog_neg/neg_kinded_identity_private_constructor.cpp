// Negative compile test. This file must fail to compile.
//
// The constructor of KindedIdentity is private, and its check door is the one
// way to it.  A caller that builds a kinded identity directly would give a
// CogMimic an identity of a different kind, or the zero identifier, which
// the door refuses.

#include <crucible/cog/CogIdentity.h>

namespace cog = crucible::cog;

int main() {
    cog::CogIdentity identity{};
    identity.kind = cog::CogKind::NicPort;
    const cog::KindedIdentity<cog::CogKind::Gpu> forged{::fixy::erase_brand(::fixy::to(identity))};
    return static_cast<int>(forged.identity().kind);
}
