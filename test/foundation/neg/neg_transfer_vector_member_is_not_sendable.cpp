// Negative-compile test. This file must fail to compile.
//
// No rule of the transfer walk names a vector type, so a class that holds one holds no
// property.  The list of the walk engine drops a vector type, as it drops a scalar, so the
// walk judges the type of each part before it lists the part (TransferRefusal of
// foundation/Transfer.h).

#include <foundation/Transfer.h>

namespace {

using FourLanes = float __attribute__((vector_size(16)));

struct LaneBatch {
    int count = 0;
    FourLanes lanes{};
};

}  // namespace

static_assert(::foundation::transfer::Sendable<LaneBatch>);

int main() { return 0; }
