// The bodies of the slab heap of the allocator of the base
// (foundation/alloc/SlabHeap.h, the slab heap).  This file holds no variable:
// each link and each mark is a field of a record of the metadata region.

#include <foundation/alloc/SlabHeap.h>

#include <foundation/Platform.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::alloc {

namespace {

// The Built of a link that is not none.  Each caller tests the link first,
// or holds a link of a slab below the root, so the check of expect folds
// away or holds the shape of the heap.
[[nodiscard]] SlabBuilt built_of(SlabLink link) noexcept {
    return link.built().expect("a link of a slab heap that is not none names a built slab");
}

// Takes the next sibling of a slab off it, and gives that sibling.  The slab
// keeps no sibling link.
[[nodiscard]] SlabLink detach_next(SlabMeta& meta) noexcept {
    SlabLink const next = meta.heap_next();
    meta.set_heap_next(SlabLink{});
    meta.set_heap_prev(SlabLink{});
    return next;
}

}  // namespace

// The root of the result has no sibling either: the root with the higher
// index becomes the first child of the other.
SlabBuilt SlabHeap::meld_(SlabView records, SlabBuilt first, SlabBuilt second) noexcept {
    bool const is_first_lower = first < second;
    SlabBuilt const winner = is_first_lower ? first : second;
    SlabBuilt const loser = is_first_lower ? second : first;
    auto const top = records.at(winner);
    auto const child = records.at(loser);
    SlabLink const old_child = top->heap_child();
    child->set_heap_prev(SlabLink{winner});
    child->set_heap_next(old_child);
    if (!old_child.is_none()) records.at(built_of(old_child))->set_heap_prev(SlabLink{loser});
    top->set_heap_child(SlabLink{loser});
    return winner;
}

// The root has no sibling.  Complexity: linear in the siblings, O(log n)
// amortized over the heap.
SlabLink SlabHeap::merge_siblings_(SlabView records, SlabLink first) noexcept {
    if (first.is_none()) return SlabLink{};
    // The first pass melds each pair from the left.  The melded roots form a
    // list through their next links, the last pair first.
    SlabLink pairs{};
    SlabLink cursor = first;
    while (!cursor.is_none()) {
        SlabBuilt const left = built_of(cursor);
        SlabLink const right = detach_next(*records.at(left));
        SlabBuilt melded = left;
        SlabLink after{};
        if (!right.is_none()) {
            SlabBuilt const right_slab = built_of(right);
            after = detach_next(*records.at(right_slab));
            melded = meld_(records, left, right_slab);
        }
        records.at(melded)->set_heap_next(pairs);
        pairs = SlabLink{melded};
        cursor = after;
    }
    // The second pass melds each pair into the tree from the right.
    SlabBuilt root = built_of(pairs);
    SlabLink rest = detach_next(*records.at(root));
    while (!rest.is_none()) {
        SlabBuilt const next = built_of(rest);
        SlabLink const after = detach_next(*records.at(next));
        root = meld_(records, root, next);
        rest = after;
    }
    return SlabLink{root};
}

// The next slab is the next sibling, or the next sibling of the nearest
// ancestor that has one, or none at the end of the walk.  The parent of a
// list of siblings is the last link of its first child, so the climb walks
// the list back one time.
SlabLink SlabHeap::next_in_walk_(SlabView records, SlabBuilt slab) noexcept {
    SlabBuilt current = slab;
    for (;;) {
        auto const meta = records.at(current);
        if (!meta->heap_next().is_none()) return meta->heap_next();
        SlabLink child{current};
        SlabLink prev = meta->heap_prev();
        while (!prev.is_none() && records.at(built_of(prev))->heap_child() != child) {
            child = prev;
            prev = records.at(built_of(prev))->heap_prev();
        }
        if (prev.is_none()) return SlabLink{};
        current = built_of(prev);
    }
}

core::ElementCount SlabHeap::count(SlabView records) const noexcept {
    std::size_t total = 0;
    SlabLink slab = root_;
    while (!slab.is_none()) {
        ++total;
        SlabBuilt const current = built_of(slab);
        SlabLink const child = records.at(current)->heap_child();
        slab = child.is_none() ? next_in_walk_(records, current) : child;
    }
    return core::ElementCount{total};
}

DetachedSlab SlabHeap::prove_detached(SlabView records, SlabBuilt slab) noexcept {
    // The mark is metadata in memory, so the test runs in each build: a slab
    // that a heap holds would enter a second heap.
    CRUCIBLE_FATAL_INVARIANT(records.at(slab)->heap_mark() == SlabHeapId::none);
    return DetachedSlab{slab};
}

void SlabHeap::insert(SlabView records, DetachedSlab&& slab) noexcept {
    SlabBuilt const built = slab.slab();
    std::move(slab).enter_heap_();
    auto const meta = records.at(built);
    // A detached slab has no link and no mark: its doors clear them, and a
    // fresh record is zero bytes.  The records are metadata in memory, so each
    // check is a fatal invariant in each build.
    CRUCIBLE_FATAL_INVARIANT(meta->heap_child().is_none());
    CRUCIBLE_FATAL_INVARIANT(meta->heap_next().is_none());
    CRUCIBLE_FATAL_INVARIANT(meta->heap_prev().is_none());
    CRUCIBLE_FATAL_INVARIANT(SlabLink{built} != root_);
    meta->set_heap_mark(id_);
    root_ = root_.is_none() ? SlabLink{built} : SlabLink{meld_(records, built_of(root_), built)};
}

core::Option<DetachedSlab> SlabHeap::pop_min(SlabView records) noexcept {
    if (root_.is_none()) return core::none;
    SlabBuilt const top = built_of(root_);
    auto const meta = records.at(top);
    // The records are metadata in memory, so the test of the mark runs in
    // each build (the heap id).
    CRUCIBLE_FATAL_INVARIANT(meta->heap_mark() == id_);
    root_ = merge_siblings_(records, meta->heap_child());
    meta->set_heap_child(SlabLink{});
    meta->set_heap_mark(SlabHeapId::none);
    return core::Option<DetachedSlab>::some(DetachedSlab{top});
}

DetachedSlab SlabHeap::remove(SlabView records, SlabBuilt slab) noexcept {
    auto const meta = records.at(slab);
    // A slab of another heap would leave its tree, and its children would
    // join this one, so the test of the mark comes before each link changes
    // (the heap id).
    CRUCIBLE_FATAL_INVARIANT(meta->heap_mark() == id_);
    if (SlabLink{slab} == root_) return pop_min(records).expect("the root of a heap is a slab of the heap");
    SlabLink const prev = meta->heap_prev();
    SlabLink const next = meta->heap_next();
    // A slab of the heap below the root has a parent or a last sibling, so
    // built_of holds the shape of the heap.
    auto const prev_meta = records.at(built_of(prev));
    if (prev_meta->heap_child() == SlabLink{slab}) {
        prev_meta->set_heap_child(next);
    } else {
        prev_meta->set_heap_next(next);
    }
    if (!next.is_none()) records.at(built_of(next))->set_heap_prev(prev);
    SlabLink const children = merge_siblings_(records, meta->heap_child());
    meta->set_heap_child(SlabLink{});
    meta->set_heap_next(SlabLink{});
    meta->set_heap_prev(SlabLink{});
    meta->set_heap_mark(SlabHeapId::none);
    if (!children.is_none()) root_ = SlabLink{meld_(records, built_of(root_), built_of(children))};
    return DetachedSlab{slab};
}

}  // namespace foundation::alloc
