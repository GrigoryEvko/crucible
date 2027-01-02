// Negative compile test.  This file must fail to compile.
//
// A body that captures nothing can name an object of static storage.  So a door
// that reads what a body captures does not see this context, and the body could
// wait with it.  The source of each context states no_static_storage{}, so a
// static object of a context is refused, also a const one.  The checks of
// foundation/effects/Ctx.h name the mark of each source.

#include <foundation/effects/Ctx.h>

namespace {

namespace fe = ::foundation::effects;

constexpr fe::detail::ctx_witnesses::BgWitness of_background{fe::testing::bg()};

}  // namespace

int main() { return 0; }
