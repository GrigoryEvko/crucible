#pragma once

// The arena that ends with its last share, in namespace fixy.  foundation/core/SharedArena.h
// tells when to use it, and what its end costs.  Each line is a using-declaration of the one
// entity, as in fixy/Core.h.
//
//   mint_shared_arena<Tag>(alloc, block_size)
//                                  the writer of the arena, with the first share
//   KeptWord<T, Tag, Authority>    a word of a table that owns a share, with a replace
//   ReplacedShares                 the shares that the replaces of the table took out
//
// The share ArenaKept and the slot KeptSlot are in fixy/Core.h, because each object of an arena
// can hold a slot.  This family stays out of fixy/Core.h, because few units make such an arena.

#include <foundation/core/KeptWord.h>
#include <foundation/core/SharedArena.h>

namespace fixy {

using ::foundation::core::kept_word_key;
using ::foundation::core::KeptWord;
using ::foundation::core::mint_shared_arena;
using ::foundation::core::ReplacedShares;
using ::foundation::core::SharedArena;

}  // namespace fixy
