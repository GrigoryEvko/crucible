#pragma once

// The levels of the gates of the product (the level of a gate of
// foundation/effects/Ctx.h).
//
// Each level of the product is below each level of fixy and of foundation,
// because product code holds its gate and calls down into the base.  Inside
// the product, a gate gets its level from the gates that its holder can take
// while it holds it: a gate whose holder takes no other gate has the top of
// the range, 255.  A gate whose holder takes a gate of the product gets a
// value below the value of that gate.
//
// Two gates of one level do not nest.  Each gate below is a leaf today, so
// each has 255, and none of them nests in another.

#include <cstdint>

namespace crucible {

enum class GateLevel : std::uint8_t {
    // The lock of the state of a connection pool
    // (crucible/cntp/ConnectionPoolRuntime.h).  Each body works on the state
    // alone, and the lease runs its body with the lock free.
    connection_pool = 255,

    // The lock of the start of a flow of a credit flow control
    // (crucible/cntp/BackpressureRuntime.h).  Its body works on atomics alone.
    credit_flow_start = 255,

    // The lock of the plan and the audit log of a path swapper
    // (crucible/cntp/PathSwap.h).  Each body works on the guarded fields and
    // the atomic state alone.  A commit mints its session after the lock.
    path_swap = 255,

    // The lock of the hot region registry (crucible/warden/Registry.h).  Its
    // door takes no context, and each body works on the list of the regions
    // alone.
    region_registry = 255,
};

}  // namespace crucible
