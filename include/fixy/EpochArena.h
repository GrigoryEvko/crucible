#pragma once

// The epoch arenas of foundation/alloc/EpochArena.h in namespace fixy.  Each
// line is a using-declaration of the one entity, as in fixy/Core.h.  The
// family stays out of fixy/Core.h, because few units open an epoch, and its
// header includes the page source of the host (foundation/os/PageSource.h).
// So only those units parse the two headers.  The name Epoch of an epoch
// stays ::foundation::alloc::Epoch, because fixy::Epoch names a different
// type.

#include <foundation/alloc/EpochArena.h>

namespace fixy {

using ::foundation::alloc::epoch_plan_bytes;
using ::foundation::alloc::epoch_run_bytes;
using ::foundation::alloc::EpochArena;
using ::foundation::alloc::EpochBacking;
using ::foundation::alloc::EpochFull;
using ::foundation::alloc::EpochOf;
using ::foundation::alloc::EpochPlan;
using ::foundation::alloc::EpochSlot;
using ::foundation::alloc::EpochSpend;
using ::foundation::alloc::mint_epoch_arena;
using ::foundation::alloc::try_back_epoch_arena;

}  // namespace fixy
