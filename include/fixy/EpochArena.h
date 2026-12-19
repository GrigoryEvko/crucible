#pragma once

// The epoch arenas of foundation/alloc/EpochArena.h in namespace fixy.  Each
// line is a using-declaration of the one entity, as in fixy/Core.h.  The
// family stays out of fixy/Core.h, because few units open an epoch, so only
// those units parse its header.  The name Epoch of an epoch stays
// ::foundation::alloc::Epoch, because fixy::Epoch names a different type.

#include <foundation/alloc/EpochArena.h>

namespace fixy {

using ::foundation::alloc::EpochArena;
using ::foundation::alloc::EpochOf;
using ::foundation::alloc::mint_epoch_arena;

}  // namespace fixy
