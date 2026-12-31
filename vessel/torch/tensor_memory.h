#pragma once

// The memory of the CPU tensors of PyTorch from the heap of Crucible, through the hook c10::SetCPUAllocator of PyTorch.
//
//   TensorMemoryStep::settle_tensor_memory(wanted)
//                     the first call of the process decides who gives the memory, and each later call changes nothing
//                     (CrucibleConfiguration.tensor_memory of vessel_api.h)
//
// Switch
//   The switch is off by default, and a process with the switch off keeps the allocator of PyTorch and pays nothing.  With
//   the switch on, each CPU tensor after the first session takes a block of the heap (foundation/core/ForeignBlock.h).
//   No code of Crucible replaces malloc, and no memory of a device changes.
//   The heap stays for the life of the process, with the highest priority of PyTorch.  So PyTorch ignores a later
//   SetCPUAllocator of another library with a lower priority, and it tells nobody.  An allocator with a priority of more
//   than 0 that another library set before the first session stays, and the switch then has no effect.
//   Each open of a session compares the allocator of PyTorch with the wish of its configuration.  The first difference in
//   the process writes one line to the standard error.
//
// Life of a block
//   PyTorch keeps the address and the deleter of each block, and it calls the deleter one time, on any thread.  The
//   deleter needs the address alone.  So a tensor can outlive the session: the heap, the allocator object and the code of
//   the deleter live to the end of the process, because no library of the vessel unloads (-z nodelete).
//   A tensor of before the switch keeps the deleter of the allocator that made it, and a storage keeps the allocator that
//   it started with for a later resize_.  So the two allocators live beside each other, and each block goes back to its own.
//   oneDNN is the exception: it frees each buffer through the allocator that PyTorch has at that time.  So the deleter
//   tells its own blocks by their address, and it gives each other one to the allocator of before.
//
// What the allocator of PyTorch also does
//   The take and the end of each block go to the memory view of the profiler.  A tensor of no byte has the null address.
//   The allocator of before gives each block that the heap refuses, such as one of more than 1 TiB (kMaxBlockBytes of
//   foundation/alloc/Layout.h) or one under a limit of the address space.  When it refuses the block too, it raises the
//   error of PyTorch, whose text programs search for to pick a smaller batch.  The heap refuses a tensor before its window
//   is full, so Crucible itself still gets its small blocks (the blocks of an address of foundation/alloc/AmbientBlock.h).
//   The heap ignores THP_MEM_ALLOC_ENABLE of PyTorch, so a tensor gets no huge pages from it.
//   Pinned memory, shared memory of a data loader and the memory of a NumPy array come from other places of PyTorch, and
//   they stay there.

#include "vessel_api.h"

#include <foundation/Platform.h>

#include <cstdint>

namespace crucible::vessel {

// The last step of the open of a session (session_steps.h).
struct TensorMemoryStep {
    // A CRUCIBLE_TENSOR_MEMORY_* value, which the create of the Vigil of the session checked.  The caller holds the one
    // producer role of the process, so no two calls run at the same time.  PyTorch says that its hook is not safe beside
    // a take of another thread, so a program opens its first session before it starts threads that make tensors.
    static void settle_tensor_memory(std::uint32_t wanted) noexcept;
};

}  // namespace crucible::vessel
