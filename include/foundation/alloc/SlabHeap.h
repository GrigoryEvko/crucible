#pragma once

// The slab heap of the allocator of the base: a pairing heap of the slabs of
// one heap, keyed by the index of the record of a slab, with the removal of
// each slab (the slab heap).
//
//   SlabHeap                    the root of one slab heap: none, or the link
//                               of the slab with the lowest index
//   heap.insert(records, slab)  puts a slab that is in no heap into the heap
//   heap.pop_min(records)       the link of the lowest slab, out of the heap,
//                               or none
//   heap.remove(records, slab)  takes a slab of the heap out of the heap
//
// Slab heap
//   A refill takes the slab with the lowest address first, so the live
//   blocks pack toward the low slabs, and the high slabs and chunks can empty
//   (design 5.8).  The partial slabs of each class and the empty slabs of
//   each slab kind are thus each one heap of slabs, keyed by the index of the
//   record of a slab, which keeps the order of the addresses (the records of
//   foundation/alloc/Metadata.h).  A flush can make each slab of a heap
//   empty, so each heap takes out each slab, not only its lowest.
//
//   The heap is a pairing heap (Fredman, Sedgewick, Sleator and Tarjan,
//   1986).  It is a tree in which each parent has a lower index than each of
//   its children.  Each slab holds three links in its SlabMeta: its first
//   child, its next sibling, and its last sibling, or its parent when it is a
//   first child.  The root has no sibling.  The steps:
//     meld      the root with the higher index becomes the first child of
//               the other root.  O(1)
//     insert    melds the slab with the root.  O(1)
//     pop_min   takes the root out, and melds its children in two passes:
//               each pair from the left, and then each melded pair from the
//               right into one tree.  O(log n) amortized
//     remove    cuts the slab out of its list of siblings, melds its children
//               in two passes, and melds the result with the root.  The root
//               is a pop_min.  O(log n) amortized
//   The links are fields of the records, so a heap allocates nothing, and a
//   slab is in one heap at most.  jemalloc keeps its extents in pairing heaps
//   too (ph.h, by recall).  A link is a RecordLink of
//   foundation/alloc/Records.h: the index of a slab record plus one, so a
//   record of zero bytes is in no heap.
//
//   One thread changes a heap and the links of its slabs: the owner thread of
//   the HeapState that holds the root.  A slab enters a heap as a SlabBuilt,
//   and a link holds only a Built, so each link names a built record.
//
// This header is in the layer F0_primitives of utils/rule-table.txt, beside
// foundation/alloc/Metadata.h.  src/foundation/alloc/SlabHeap.cpp holds the
// bodies.

#include <foundation/alloc/Metadata.h>
#include <foundation/core/Quantity.h>

namespace foundation::alloc {

// The root of one slab heap (the slab heap).  A new heap is empty.
class SlabHeap final {
public:
    constexpr SlabHeap() noexcept = default;

    [[nodiscard]] constexpr bool is_empty() const noexcept { return root_.is_none(); }

    // The link of the slab with the lowest index, or none for an empty heap.
    [[nodiscard]] constexpr SlabLink min() const noexcept { return root_; }

    // Puts a slab that is in no heap into this heap.  Complexity: O(1).
    void insert(SlabView records, SlabBuilt slab) noexcept;

    // Takes the slab with the lowest index out of this heap and gives its
    // link, or gives none for an empty heap.  The slab leaves with no link.
    // Complexity: O(log n) amortized over the slabs of the heap.
    [[nodiscard]] SlabLink pop_min(SlabView records) noexcept;

    // Takes a slab of this heap out of it.  The slab leaves with no link.
    // Complexity: O(log n) amortized over the slabs of the heap.
    void remove(SlabView records, SlabBuilt slab) noexcept;

    // The count of the slabs of this heap, by a walk of its links that keeps
    // no memory of its own: down each first child, then to the next sibling,
    // or up the last links to the parent.  The census of a heap reads it.
    // Complexity: linear in the slabs of the heap.
    [[nodiscard]] ::foundation::core::ElementCount count(SlabView records) const noexcept;

private:
    // Melds two roots that have no sibling, and gives the root of the
    // result.  The two roots can swap with no change of meaning.  O(1).
    [[nodiscard]] static SlabBuilt meld_(SlabView records, SlabBuilt first, SlabBuilt second) noexcept;

    // Melds a list of siblings into one tree in two passes, and gives the
    // link of its root, or none for an empty list.
    [[nodiscard]] static SlabLink merge_siblings_(SlabView records, SlabLink first) noexcept;

    // The slab of a walk of count after a slab with no child.
    [[nodiscard]] static SlabLink next_in_walk_(SlabView records, SlabBuilt slab) noexcept;

    SlabLink root_{};
};

}  // namespace foundation::alloc
