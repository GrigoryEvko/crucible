#pragma once

// The calls of the allocation door of foundation/core/Heap.h that a test
// makes, for a test that counts the allocations of an owner.
//
//   heap_takes()                  the takes of the door that gave storage
//   heap_gives()                  the blocks that the door got back
//   require_one_allocator(test)   ends the test when the allocator of the C
//                                 library got a different count of calls than
//                                 the door made, or none
//   fills_its_slot(capacity, element_bytes)
//                                 true when the slot of so many elements has no
//                                 room for one more, or when they have no size
//                                 class.  A growable owner takes storage only
//                                 when an element does not fit, so its size at
//                                 the next take is its capacity
//
// The target of the test links with the linker option --wrap for each take
// and each release of the door, and for malloc, aligned_alloc, calloc and free
// (crucible_counted_heap_test of test/foundation/CMakeLists.txt).  Each call
// of the door then goes through a wrapper of heap_call_counts.cpp, which
// counts it.  The door has the same words in each build, so the counts hold on
// the allocator of the C library and on the allocator of the base.  The
// allocator of the C library gets one call for each call of the door, and the
// allocator of the base gets none of them.
//
// On the allocator of the base, the unit of an owner with a constant layout can
// hold the pop and the push of a slot itself (the path of
// foundation/core/Storage.h), and no wrapper sees them.  So a counted test gives
// a Box and a Hole an object past the largest slot, for which each build calls
// the door.
//
// The shared libraries of the process, such as libstdc++, call the allocator
// with no wrapper, so the counts hold only the calls of the code that the link
// of the test holds.  The counts hold the calls of each thread, so a test with
// some threads reads them after it joined those threads.  A death test counts in
// its child only.

#include <fixy/Ctx.h>

#include <cstddef>

namespace crucible::test {

[[nodiscard]] std::size_t heap_takes() noexcept;
[[nodiscard]] std::size_t heap_gives() noexcept;

void require_one_allocator(::fixy::TestRunnerCtx const& test) noexcept;

[[nodiscard]] bool fills_its_slot(std::size_t capacity, std::size_t element_bytes) noexcept;

}  // namespace crucible::test
