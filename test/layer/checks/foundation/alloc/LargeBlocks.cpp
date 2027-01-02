// The compile-time checks of foundation/alloc/LargeBlocks.h.

#include <foundation/alloc/LargeBlocks.h>

#include <foundation/alloc/LargeSpace.h>
#include <foundation/alloc/Layout.h>
#include <foundation/os/PageSource.h>

#include <type_traits>

namespace foundation::alloc {

// The blocks of the process have one set of spaces, at one place.
static_assert(!std::is_copy_constructible_v<LargeBlocks> && !std::is_move_constructible_v<LargeBlocks>);
static_assert(!std::is_copy_assignable_v<LargeBlocks> && !std::is_move_assignable_v<LargeBlocks>);

// The object ends with no code, so a thread that runs past the end of the program can still give a block.
static_assert(std::is_trivially_destructible_v<LargeBlocks>);

// Each block past the largest slot has the granules of the shortest one, and a whole count of granules holds the largest one.
static_assert(kLargestSlotBytes == kFewestGranules * kGranuleBytes && kMostLargeBytes % kGranuleBytes == 0);

// One call of the kernel takes the runs of a step.
static_assert(kRunsOfCall <= os::kMaxDecommitRanges);

}  // namespace foundation::alloc
