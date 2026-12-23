// The compile-time checks of foundation/alloc/HeapFront.h.

#include <foundation/alloc/HeapFront.h>

#include <foundation/alloc/ChunkMap.h>
#include <foundation/reflect/NamedBytes.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// A front is 2,144 bytes: the map word at offset 0 and the own entry at offset
// 8, the shape of the free test of the design probe, then the window and the
// fields of the slow paths to the end of the first cache line, and then the 65
// bins of 32 bytes with their erased marks in bit 0 of head.  NamedBytes names
// each byte.
static_assert(sizeof(HeapFront) == 64 + 65 * 32 && alignof(HeapFront) == 8);
static_assert(::foundation::reflect::NamedBytes<HeapFront> && HeapFront::has_probe_shape());

// A new front names no window and owns no chunk, so the sentinel front starts
// with no map and the entry none (the sentinel).
static_assert(HeapFront{}.chunk_map().is_empty() && HeapFront{}.self() == ChunkOwner::none);
static_assert(is_sentinel(HeapFront{}));

// A front lives at its place, and its end does nothing, so the cell of a thread
// can name the sentinel front after each static object ended.
static_assert(!std::is_copy_constructible_v<HeapFront> && !std::is_copy_assignable_v<HeapFront>);
static_assert(std::is_trivially_destructible_v<HeapFront> && std::is_standard_layout_v<HeapFront>);

// The cell of a thread is one word (the cell).
static_assert(sizeof(tls_heap_) == 8);

// The erased mark is the top mark of the head of a bin, so the push of an erased
// release sets it with no mask.
static_assert(detail::BinHead{}.with_top_mark().mark() == detail::BinMark::erased);

// The count of the ticks is one word of 64 bits, which no process passes.
static_assert(sizeof(HeapTick) == 8);

}  // namespace foundation::alloc
