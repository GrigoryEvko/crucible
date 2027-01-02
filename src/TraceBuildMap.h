#pragma once

// The insert of a storage into the pointer map of the build stage (TraceBuildState of
// crucible/BackgroundThread.h).  The trace build calls it for each new storage, so its body is
// inline there.  The compare of an iteration with the last built region uses the same map.

#include <crucible/BackgroundThread.h>
#include <foundation/Platform.h>

#include <cstdint>

namespace crucible {

CRUCIBLE_INLINE BackgroundThread::InsertResult
BackgroundThread::TraceBuildState::insert_storage(::foundation::effects::Alloc a, PtrMapKey key, StorageSource source,
                                                  SlotId slot_id) noexcept {
    if (uint64_t{map_entries_} * 2 >= scratch_map_.size()) [[unlikely]] {
        if (grow_map(a).is_err()) return InsertResult{};
    }
    ++map_entries_;
    return ptr_map_insert(scratch_map_, map_gen_, key, source, slot_id);
}

}  // namespace crucible
