#pragma once

// The slab heap of the allocator of the base: a pairing heap of the slabs of
// one heap, keyed by the index of the record of a slab, with the removal of
// each slab (the slab heap).
//
//   SlabHeap                    one slab heap: its id, and its root, none or
//                               the link of the slab with the lowest index
//   SlabHeapRow, slab_heap_row<First, Count>()
//                               a row of heaps with the ids First on, built
//                               at compile time
//   DetachedSlab                the proof that a slab is in no heap: linear,
//                               and the one argument of an insert
//   heap.insert(records, std::move(slab))
//                               puts a detached slab into the heap
//   heap.pop_min(records)       the lowest slab out of the heap, detached, or
//                               none
//   heap.remove(records, slab)  takes a slab of the heap out of the heap,
//                               detached
//   SlabHeap::prove_detached(records, slab)
//                               the detached slab of a slab whose record is
//                               in no heap (the record mint)
//   std::move(slab).end(reason) ends the proof, and the slab stays in no heap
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
//   The links are fields of the records, so a heap allocates nothing.
//   jemalloc keeps its extents in pairing heaps too (ph.h, by recall).  A
//   link is a RecordLink of foundation/alloc/Records.h: the index of a slab
//   record plus one, so a record of zero bytes is in no heap.
//
// Heap id
//   Each heap holds an id, a SlabHeapId of foundation/alloc/Metadata.h that
//   is not none, and the heap mark of the record of each slab of the heap is
//   that id: an insert writes it, and a pop_min and a remove write none.  The
//   ids of the heaps of one HeapState differ, so the mark names the one heap
//   of a slab.  A remove and a pop_min end the process, in each build, when
//   the mark of the slab is not the id of the heap: a remove from the wrong
//   heap would cut the slab out of the other tree and meld its children into
//   this one, so each heap would hold a part of the other.  The test is one
//   compare of a byte on a cold path.  A heap has no default constructor, so
//   no heap has no id, and it does not copy or move, so no two roots name one
//   tree.  A HeapState builds its heaps in rows of slab_heap_row, at compile
//   time.
//
// Detached slab
//   A slab is in one heap at most.  The lone root of a heap has no link, as
//   a slab in no heap has, so the links alone do not tell the two apart.  The
//   heap mark does.  An insert takes only a DetachedSlab, the proof that the
//   slab is in no heap, and a DetachedSlab comes only from three doors:
//     - pop_min and remove, which take the slab out of its heap
//     - prove_detached, which reads the mark of the record, and ends the
//       process when a heap holds the slab
//   The proof is linear and owes its consume: it does not copy, an insert
//   consumes it, and end() is its one other end.  So the slab of one proof
//   enters one heap.
//
//   prove_detached is the one test of the mark at run time.  A full slab and
//   a full chunk of large runs leave each heap at one call and enter a heap
//   at a later call: a refill takes the last free slot of a slab, and a later
//   flush gives a slot back.  A proof is a value of one frame, so no proof
//   lives from the one call to the other.  The record holds the fact between
//   the two calls, and the record mint reads it there.  A fresh record is
//   zero bytes, so its mark is none.
//
//   One thread changes a heap, the links and the marks of its slabs: the
//   owner thread of the HeapState that holds the root.  A link holds only a
//   Built, so each link names a built record.
//
// This header is in the layer F0_primitives of utils/rule-table.txt, beside
// foundation/alloc/Metadata.h.  src/foundation/alloc/SlabHeap.cpp holds the
// bodies.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::alloc {

// The proof that a slab is in no slab heap (the detached slab).  Only the
// doors of SlabHeap make one, and an insert or end() consumes it.
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::transfer::not_sendable{}]] DetachedSlab final {
public:
    DetachedSlab(DetachedSlab const&) = delete("a detached slab enters one heap: a copy would put it into two");
    DetachedSlab& operator=(DetachedSlab const&) = delete("a detached slab enters one heap");
    constexpr DetachedSlab(DetachedSlab&&) noexcept = default;
    DetachedSlab& operator=(DetachedSlab&&) = delete("a proof names one slab for its life");
    ~DetachedSlab() = default;

    // The slab of the proof.
    [[nodiscard]] constexpr SlabBuilt slab() const noexcept { return slab_; }

    // Ends the proof with the reason of the caller: the slab stays in no
    // heap, and its record holds that fact for a later prove_detached.
    [[= ::foundation::linear::drop_door{}]] void end(::foundation::core::TextView reason) && noexcept {
        static_cast<void>(reason);
    }

private:
    friend class SlabHeap;

    constexpr explicit DetachedSlab(SlabBuilt slab) noexcept : slab_{slab} {}

    // The consume of an insert: the heap holds the slab from then on.
    constexpr void enter_heap_() && noexcept {}

    // The Built holds a byte_seal of foundation/ByteSeal.h, so no bit cast
    // builds a proof, and a second seal would add a byte.
    SlabBuilt slab_;
};

// One slab heap (the slab heap): its id and its root.  A new heap is empty.
class SlabHeap final {
public:
    // The heap of the id, which is not none (the heap id).
    constexpr explicit SlabHeap(SlabHeapId id) noexcept : id_{id} { CRUCIBLE_FATAL_INVARIANT(id != SlabHeapId::none); }

    SlabHeap(SlabHeap const&) = delete("a heap lives at its place: a copy would give two roots of one tree");
    SlabHeap& operator=(SlabHeap const&) = delete("a heap lives at its place");

    [[nodiscard]] constexpr bool is_empty() const noexcept { return root_.is_none(); }

    // The link of the slab with the lowest index, or none for an empty heap.
    [[nodiscard]] constexpr SlabLink min() const noexcept { return root_; }

    // The id of this heap: the heap mark of each slab that it holds.
    [[nodiscard]] constexpr SlabHeapId id() const noexcept { return id_; }

    // Puts the detached slab into this heap, and writes the id of the heap
    // into its mark.  Complexity: O(1).
    void insert(SlabView records, DetachedSlab&& slab) noexcept;

    // A named proof stays with the caller, so an insert of it would leave a
    // second name for a slab in a heap.
    void insert(SlabView records, DetachedSlab& slab) = delete("an insert takes the proof that the caller gives up: "
                                                               "pass it with std::move");

    // Takes the slab with the lowest index out of this heap, detached, or
    // gives none for an empty heap.  The slab leaves with no link and the
    // mark none.  A root whose mark is not the id of this heap ends the
    // process.  Complexity: O(log n) amortized over the slabs of the heap.
    [[nodiscard]] ::foundation::core::Option<DetachedSlab> pop_min(SlabView records) noexcept;

    // Takes a slab of this heap out of it, detached.  The slab leaves with no
    // link and the mark none.  A slab whose mark is not the id of this heap
    // ends the process, in each build, before a link changes (the heap id).
    // Complexity: O(log n) amortized over the slabs of the heap.
    [[nodiscard]] DetachedSlab remove(SlabView records, SlabBuilt slab) noexcept;

    // The detached slab of a slab whose record is in no heap (the record
    // mint of the detached slab).  A slab that a heap holds ends the process,
    // in each build.  Complexity: O(1), one load.
    [[nodiscard]] static DetachedSlab prove_detached(SlabView records, SlabBuilt slab) noexcept;

    // The count of the slabs of this heap, by a walk of its links that keeps
    // no memory of its own: down each first child, then to the next sibling,
    // or up the last links to the parent.  The census of a heap reads it.
    // Complexity: linear in the slabs of the heap.
    [[nodiscard]] ::foundation::core::ElementCount count(SlabView records) const noexcept;

    // Calls visit with each slab of this heap one time, by the walk of count.  The
    // order is the order of the links, which the takes and the inserts give, so it
    // is no order of the addresses.  visit changes no heap.  Complexity: linear in
    // the slabs of the heap, and one call for each.
    template <class Visit>
        requires std::is_nothrow_invocable_v<Visit const&, SlabBuilt>
    void visit_each(SlabView records, Visit const& visit) const noexcept {
        SlabLink slab = root_;
        while (!slab.is_none()) {
            SlabBuilt const current = slab.built().expect("a link of a slab heap that is not none names a built slab");
            ::foundation::linear::call_lent(visit, current);
            SlabLink const child = records.at(current)->heap_child();
            slab = child.is_none() ? next_in_walk_(records, current) : child;
        }
    }

private:
    // Melds two roots that have no sibling, and gives the root of the
    // result.  The two roots can swap with no change of meaning.  O(1).
    [[nodiscard]] static SlabBuilt meld_(SlabView records, SlabBuilt first, SlabBuilt second) noexcept;

    // Melds a list of siblings into one tree in two passes, and gives the
    // link of its root, or none for an empty list.
    [[nodiscard]] static SlabLink merge_siblings_(SlabView records, SlabLink first) noexcept;

    // The slab of a walk after a slab with no child.
    [[nodiscard]] static SlabLink next_in_walk_(SlabView records, SlabBuilt slab) noexcept;

    SlabLink root_{};
    SlabHeapId id_{SlabHeapId::none};
    std::uint8_t id_padding_[3]{};
};

// A row of Count slab heaps, whose ids are First, First + 1 and on (the heap
// id).  slab_heap_row builds it.
template <std::size_t Count>
struct SlabHeapRow final {
    SlabHeap heaps[Count];
};

namespace detail {

template <SlabHeapId First, std::size_t... Positions>
[[nodiscard]] consteval SlabHeapRow<sizeof...(Positions)>
slab_heap_row_(std::index_sequence<Positions...> /*positions*/) noexcept {
    return SlabHeapRow<sizeof...(Positions)>{{SlabHeap{SlabHeapId{::foundation::core::wrapping_narrow<std::uint8_t>(
        std::size_t{static_cast<std::uint8_t>(First)} + Positions)}}...}};
}

}  // namespace detail

// The row of Count heaps with the ids First to First + Count - 1, at compile
// time.  The ids stay in one byte, and none is no id of a row.
template <SlabHeapId First, std::size_t Count>
    requires(First != SlabHeapId::none && Count != 0 && std::size_t{static_cast<std::uint8_t>(First)} + Count <= 256)
[[nodiscard]] consteval SlabHeapRow<Count> slab_heap_row() noexcept {
    return detail::slab_heap_row_<First>(std::make_index_sequence<Count>{});
}

}  // namespace foundation::alloc
