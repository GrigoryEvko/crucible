#pragma once

// The generation of a storage: the generation of the data block of its
// c10::StorageImpl, which the patched PyTorch keeps
// (patches/pytorch-crucible-storage-generation.patch).
//
// The key of a storage in the build of a region is its data address and its
// generation (crucible::storage_key).  The allocator of PyTorch can give the
// address of a dead block to a new block, so the address alone names two
// blocks.  PyTorch gives each StorageImpl, and each new data block of a
// StorageImpl, the next value of one counter of the process.  So a free and a
// new block at one address give two keys, on each device and from each
// allocator, also for a storage that lived before the session.
//
// The record keeps the low 31 bits of the count (StorageGeneration::known).
// Two blocks at one address collide only when their counts lie a multiple of
// 2^31 apart, and the ops of one build window are far fewer.
//
// The ABI.  The vessel reads StorageImpl::generation(), a member of the
// patched layout.  An unpatched libc10 has no such member, and a read of its
// offset would give another field in silence.  So the dispatch library calls
// c10::impl::storage_generation_abi_version() at its load (the check of
// crucible_fallback.cpp): an unpatched libc10 has no such symbol, and the
// load fails with an undefined symbol.

#include <crucible/Types.h>
#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <c10/core/StorageImpl.h>

#include <cstdint>

namespace crucible::vessel {

// The version of the storage generation of the patch that the vessel reads.
inline constexpr uint32_t kStorageGenerationAbi = 1;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[storage-generation-field]: the generation is a field of the StorageImpl of the patched PyTorch")

// The generation of a storage: the low 31 bits of the count of its data
// block.  One load.
[[nodiscard]] inline crucible::StorageGeneration generation_of(const c10::StorageImpl& storage) noexcept {
    return crucible::StorageGeneration::known(
        crucible::AllocationCount{::fixy::wrapping_narrow<uint32_t>(storage.generation())});
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace crucible::vessel
