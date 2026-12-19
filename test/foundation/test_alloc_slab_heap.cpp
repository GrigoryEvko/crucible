// The slab heap of foundation/alloc/SlabHeap.h over the slab records of a
// window of 1 GiB, against an oracle of the slabs that the heap holds.
//
//   - A Philox sequence of kSteps steps inserts, pops and removes the slabs of
//     kChunks chunks, the slab 0 among them.  After each step the lowest slab
//     of the heap is the lowest slab of the oracle.  Every kWalkEvery steps a
//     walk of the tree checks each link: each child has a higher index than
//     its parent, the last link of each slab names its parent or its last
//     sibling, the root has no sibling, the tree holds each slab of the
//     oracle one time, and the count of the heap is the count of the oracle.
//   - At the end, a pop of each slab gives the slabs of the oracle in
//     ascending order, and the heap ends empty.
//   - A removal of the root, of a first child and of a later sibling, each
//     with the order of the rest after it.
//   - The mark of each slab is the id of its heap while the heap holds it,
//     and none after.  The proof of a slab of a heap for a second heap, and a
//     remove of it from a second heap, end the process in a child: the lone
//     root, and a slab below the root.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Records.h>
#include <foundation/alloc/SlabHeap.h>
#include <foundation/alloc/Window.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Philox.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// The chunks whose slabs the test uses, and their slabs.
constexpr std::size_t kChunks = 16;
constexpr std::size_t kSlabs = kChunks * alloc::kUnitsPerChunk;
// The steps of the sequence, and the steps between two walks of the tree.
constexpr std::size_t kSteps = 20000;
constexpr std::size_t kWalkEvery = 500;
// The key of the Philox stream of the sequence.
constexpr std::uint64_t kSequenceKey = 0x534c41425f484541ULL;
// The window of the test: the smallest size of the ladder.
constexpr std::size_t kWindowBytes = std::size_t{1} << 30;

using SlabSlot = core::Index<kSlabs>;
using ChunkSlot = core::Index<kChunks>;

// The word of draw INDEX of the stream of the sequence.
[[nodiscard]] std::uint32_t draw_of(std::size_t index) noexcept {
    core::Philox4x32::Counter const words = core::Philox4x32::generate(std::uint64_t{index / 4}, kSequenceKey);
    return words.at(core::Index<4>::check(index % 4).expect("a word of a block lies below 4"));
}

[[nodiscard]] SlabSlot slot_of(std::size_t raw) noexcept {
    return SlabSlot::check(raw).expect("a slab of the test lies below kSlabs");
}

// The Built of a link that names a slab.
[[nodiscard]] alloc::SlabBuilt built_of(alloc::SlabLink link) noexcept {
    return link.built().expect("a link of the test names a slab");
}

// The index of the record of a linked slab: the chunks of the test are the
// first chunks of the window, so it lies below kSlabs.
[[nodiscard]] std::size_t raw_of(alloc::SlabLink link) noexcept { return built_of(link).index().raw(); }

// The chunk source of the test with the first kChunks chunks of its window
// started and the record of each of their units built, and the link of each
// slab.
struct Records {
    alloc::ChunkSource source;
    alloc::SlabView records{};
    core::FixedArray<alloc::SlabLink, kSlabs> links{};

    explicit Records(alloc::Window&& window) noexcept : source{std::move(window)} {
        for (ChunkSlot const slot : core::IndexRange<kChunks>{}) {
            alloc::ClaimedChunk claim = source.claim_chunk().expect("a window of 1 GiB holds 16 chunks");
            alloc::OwnedChunk const owned =
                source.start_chunk(std::move(claim), alloc::owner_entry_of(alloc::HeapId{1}))
                    .expect("the kernel commits the records of the test");
            for (alloc::UnitIndex const unit : core::IndexRange<alloc::kUnitsPerChunk>{}) {
                alloc::SlabBuilt const built =
                    source.start_slab(owned, unit).expect("the kernel commits the records of the test");
                links.set(slot_of(slot.raw() * alloc::kUnitsPerChunk + unit.raw()), alloc::SlabLink{built});
            }
        }
        records = source.slab_view();
    }

    // The slab of the record index RAW: unit RAW % 32 of chunk RAW / 32.
    [[nodiscard]] alloc::SlabBuilt built_at(std::size_t raw) const noexcept { return built_of(links.at(slot_of(raw))); }

    [[nodiscard]] alloc::SlabLink link_at(std::size_t raw) const noexcept { return alloc::SlabLink{built_at(raw)}; }

    // The three links of a linked slab, by value.
    [[nodiscard]] alloc::SlabLink child_of(alloc::SlabLink slab) const noexcept {
        return records.at(built_of(slab))->heap_child();
    }
    [[nodiscard]] alloc::SlabLink next_of(alloc::SlabLink slab) const noexcept {
        return records.at(built_of(slab))->heap_next();
    }
    [[nodiscard]] alloc::SlabLink prev_of(alloc::SlabLink slab) const noexcept {
        return records.at(built_of(slab))->heap_prev();
    }
};

// The proof of the slab of the record index RAW, which is in no heap.
[[nodiscard]] alloc::DetachedSlab detached_at(Records const& state, std::size_t raw) noexcept {
    return alloc::SlabHeap::prove_detached(state.records, state.built_at(raw));
}

// The link of the lowest slab of the heap after its pop, or none for an
// empty heap.  The slab stays in no heap.
[[nodiscard]] alloc::SlabLink pop_link(alloc::SlabHeap& heap, Records const& state) noexcept {
    return heap.pop_min(state.records)
        .match(
            [](alloc::DetachedSlab popped) noexcept {
                alloc::SlabLink const link{popped.slab()};
                std::move(popped).end("the test keeps the popped slab out of each heap");
                return link;
            },
            [] noexcept { return alloc::SlabLink{}; });
}

// Removes the slab of the record index RAW from the heap.  The slab stays in
// no heap.
void remove_at(alloc::SlabHeap& heap, Records const& state, std::size_t raw) noexcept {
    heap.remove(state.records, state.built_at(raw)).end("the test keeps the removed slab out of each heap");
}

// The heap mark of the slab of the record index RAW: the id of the heap that
// holds it, or none.
[[nodiscard]] alloc::SlabHeapId mark_of(Records const& state, std::size_t raw) noexcept {
    return state.records.at(state.built_at(raw))->heap_mark();
}

// The ids of the heaps of the test: the ids of the two empty heaps of a
// HeapState.
constexpr alloc::SlabHeapId kFirstHeap = alloc::kEmptySmallHeap;
constexpr alloc::SlabHeapId kSecondHeap = alloc::kEmptyMediumHeap;

[[nodiscard]] Records start_records() noexcept {
    alloc::WindowDiagnostic diagnostic{};
    core::Result<alloc::Window, alloc::WindowFull> reserved =
        alloc::reserve_window(os::ReserveCap{kWindowBytes}, core::to(diagnostic));
    if (reserved.is_err()) fixy::fatal("{}", diagnostic.text());
    return Records{std::move(reserved).expect("a window that the ladder gave")};
}

// The state of a slab that a search of the oracle wants.
enum class Holding : std::uint8_t {
    held,
    not_held,
};

// The slabs that the heap holds, by the oracle.
struct Oracle {
    core::FixedArray<bool, kSlabs> held{};
    std::size_t count = 0;

    // Sets the slab at SLOT to the state STATE.
    void mark(SlabSlot slot, Holding state) noexcept { held.set(slot, state == Holding::held); }

    // The link of the lowest held slab, or none.
    [[nodiscard]] alloc::SlabLink lowest(Records const& state) const noexcept {
        for (SlabSlot const slot : core::IndexRange<kSlabs>{}) {
            if (held.at(slot)) return state.link_at(slot.raw());
        }
        return alloc::SlabLink{};
    }

    // The first slab at or after START, in a cycle, in the state WANT.  The
    // caller knows that one exists.
    [[nodiscard]] std::size_t find_from(SlabSlot start, Holding want) const noexcept {
        bool const is_held_wanted = want == Holding::held;
        for (std::size_t step = 0; step < kSlabs; ++step) {
            std::size_t const raw = (start.raw() + step) % kSlabs;
            if (held.at(slot_of(raw)) == is_held_wanted) return raw;
        }
        fixy::fatal("the oracle holds no slab of the wanted state");
    }
};

// True when each link of the tree is consistent and the tree holds each slab
// of the oracle one time (the walk of the header).  Complexity: linear in the
// slabs of the heap.
[[nodiscard]] bool is_tree_sound(alloc::SlabHeap const& heap, Records const& state, Oracle const& oracle) noexcept {
    alloc::SlabLink const root = heap.min();
    if (root.is_none()) return oracle.count == 0;
    if (!state.next_of(root).is_none() || !state.prev_of(root).is_none()) return false;
    core::FixedArray<alloc::SlabLink, kSlabs> pending{};
    core::FixedArray<bool, kSlabs> seen{};
    std::size_t depth = 0;
    std::size_t visited = 0;
    pending.set(slot_of(depth++), root);
    while (depth != 0) {
        alloc::SlabLink const node = pending.at(slot_of(--depth));
        SlabSlot const node_slot = slot_of(raw_of(node));
        if (!oracle.held.at(node_slot) || seen.at(node_slot)) return false;
        seen.set(node_slot, true);
        ++visited;
        alloc::SlabLink expected_prev = node;
        for (alloc::SlabLink child = state.child_of(node); !child.is_none(); child = state.next_of(child)) {
            if (!(node < child) || state.prev_of(child) != expected_prev) return false;
            if (depth == kSlabs) return false;
            pending.set(slot_of(depth++), child);
            expected_prev = child;
        }
    }
    return visited == oracle.count;
}

// True when the mark of each slab of the oracle is the id of the heap, and
// the mark of each other slab is none.  Complexity: linear in kSlabs.
[[nodiscard]] bool are_marks_right(alloc::SlabHeap const& heap, Records const& state, Oracle const& oracle) noexcept {
    bool is_right = true;
    for (SlabSlot const slot : core::IndexRange<kSlabs>{}) {
        alloc::SlabHeapId const expected = oracle.held.at(slot) ? heap.id() : alloc::SlabHeapId::none;
        is_right = is_right && mark_of(state, slot.raw()) == expected;
    }
    return is_right;
}

void sequence_follows_the_oracle(TestRunnerCtx const& test, Records const& state) {
    alloc::SlabHeap heap{kFirstHeap};
    Oracle oracle{};
    bool is_min_right = true;
    bool is_sound = true;
    for (std::size_t step = 0; step < kSteps; ++step) {
        std::uint32_t const word = draw_of(step);
        std::size_t const pick = (word >> 4) % kSlabs;
        std::uint32_t const kind = word & 7;
        if (kind < 4 && oracle.count < kSlabs) {
            std::size_t const raw = oracle.find_from(slot_of(pick), Holding::not_held);
            heap.insert(state.records, detached_at(state, raw));
            oracle.mark(slot_of(raw), Holding::held);
            ++oracle.count;
        } else if (kind < 6) {
            alloc::SlabLink const expected = oracle.lowest(state);
            alloc::SlabLink const popped = pop_link(heap, state);
            is_min_right = is_min_right && popped == expected;
            if (!popped.is_none()) {
                oracle.mark(slot_of(raw_of(popped)), Holding::not_held);
                --oracle.count;
            }
        } else if (oracle.count != 0) {
            std::size_t const raw = oracle.find_from(slot_of(pick), Holding::held);
            remove_at(heap, state, raw);
            oracle.mark(slot_of(raw), Holding::not_held);
            --oracle.count;
        }
        is_min_right = is_min_right && heap.min() == oracle.lowest(state);
        if (step % kWalkEvery == 0) {
            is_sound = is_sound && is_tree_sound(heap, state, oracle) && are_marks_right(heap, state, oracle)
                    && heap.count(state.records).raw() == oracle.count;
        }
    }
    CRUCIBLE_TEST_ASSERT(test, is_min_right);
    CRUCIBLE_TEST_ASSERT(test, is_sound && is_tree_sound(heap, state, oracle) && are_marks_right(heap, state, oracle));
    // The drain gives the held slabs in ascending order.
    bool is_ascending = true;
    std::size_t drained = 0;
    for (std::size_t raw = 0; raw < kSlabs; ++raw) {
        if (!oracle.held.at(slot_of(raw))) continue;
        alloc::SlabLink const popped = pop_link(heap, state);
        is_ascending = is_ascending && popped == state.link_at(raw);
        ++drained;
    }
    CRUCIBLE_TEST_ASSERT(test, is_ascending && drained == oracle.count);
    CRUCIBLE_TEST_ASSERT(test, heap.is_empty() && pop_link(heap, state).is_none());
    pass(test, "  sequence_follows_the_oracle: PASSED\n");
}

// The removal of the root, of a first child and of a later sibling.  Six
// inserts in ascending order make the root 0 with the children 5, 4, 3, 2
// and 1: each insert becomes the first child.  So 5 is the first child and 3
// a later sibling.
void removal_of_each_place(TestRunnerCtx const& test, Records const& state) {
    alloc::SlabHeap heap{kFirstHeap};
    Oracle oracle{};
    for (std::size_t raw = 0; raw < 6; ++raw) {
        heap.insert(state.records, detached_at(state, raw));
        oracle.mark(slot_of(raw), Holding::held);
        ++oracle.count;
    }
    CRUCIBLE_TEST_ASSERT(test, state.child_of(state.link_at(0)) == state.link_at(5));
    CRUCIBLE_TEST_ASSERT(test, is_tree_sound(heap, state, oracle) && are_marks_right(heap, state, oracle));
    remove_at(heap, state, 5);
    remove_at(heap, state, 3);
    remove_at(heap, state, 0);
    oracle.mark(slot_of(5), Holding::not_held);
    oracle.mark(slot_of(3), Holding::not_held);
    oracle.mark(slot_of(0), Holding::not_held);
    oracle.count -= 3;
    CRUCIBLE_TEST_ASSERT(test, is_tree_sound(heap, state, oracle) && are_marks_right(heap, state, oracle));
    CRUCIBLE_TEST_ASSERT(test, heap.count(state.records).raw() == 3);
    alloc::SlabLink const first = pop_link(heap, state);
    alloc::SlabLink const second = pop_link(heap, state);
    alloc::SlabLink const third = pop_link(heap, state);
    CRUCIBLE_TEST_ASSERT(test, first == state.link_at(1) && second == state.link_at(2) && third == state.link_at(4));
    CRUCIBLE_TEST_ASSERT(test, heap.is_empty());
    // Each slab leaves the heap with no link and no mark.
    bool is_unlinked = true;
    for (std::size_t raw = 0; raw < 6; ++raw) {
        alloc::SlabLink const slab = state.link_at(raw);
        is_unlinked = is_unlinked && state.child_of(slab).is_none() && state.next_of(slab).is_none()
                   && state.prev_of(slab).is_none() && mark_of(state, raw) == alloc::SlabHeapId::none;
    }
    CRUCIBLE_TEST_ASSERT(test, is_unlinked);
    pass(test, "  removal_of_each_place: PASSED\n");
}

// The text of the record mint of a slab that a heap holds.
constexpr ::fixy::TextView kHeldSlab{"fatal invariant failed: records.at(slab)->heap_mark() == SlabHeapId::none"};

// The lone root of a heap has no link, as a slab in no heap has, but its mark
// is the id of its heap.  So the proof of it for an insert into a second heap
// ends the process in a child, and one slab is in one heap at most.  A slab
// below the root, a popped root that goes back, and a removed slab show the
// other places of the mark.
void slab_of_a_heap_enters_no_second_heap(TestRunnerCtx const& test, Records const& state) {
    ::fixy::check::expect_dies(
        test,
        [&state] noexcept {
            alloc::SlabHeap first{kFirstHeap};
            alloc::SlabHeap second{kSecondHeap};
            first.insert(state.records, detached_at(state, 7));
            second.insert(state.records, detached_at(state, 7));
        },
        kHeldSlab);
    ::fixy::check::expect_dies(
        test,
        [&state] noexcept {
            alloc::SlabHeap first{kFirstHeap};
            alloc::SlabHeap second{kSecondHeap};
            first.insert(state.records, detached_at(state, 7));
            first.insert(state.records, detached_at(state, 9));
            second.insert(state.records, detached_at(state, 9));
        },
        kHeldSlab);
    // A slab out of its heap enters another one, and its mark follows it.
    alloc::SlabHeap first{kFirstHeap};
    alloc::SlabHeap second{kSecondHeap};
    first.insert(state.records, detached_at(state, 7));
    CRUCIBLE_TEST_ASSERT(test, mark_of(state, 7) == kFirstHeap);
    alloc::DetachedSlab popped = first.pop_min(state.records).expect("the heap holds one slab");
    CRUCIBLE_TEST_ASSERT(test, mark_of(state, 7) == alloc::SlabHeapId::none && first.is_empty());
    second.insert(state.records, std::move(popped));
    CRUCIBLE_TEST_ASSERT(test, mark_of(state, 7) == kSecondHeap && second.min() == state.link_at(7));
    remove_at(second, state, 7);
    CRUCIBLE_TEST_ASSERT(test, mark_of(state, 7) == alloc::SlabHeapId::none && second.is_empty());
    pass(test, "  slab_of_a_heap_enters_no_second_heap: PASSED\n");
}

// The text of a remove of a slab that another heap holds.
constexpr ::fixy::TextView kForeignSlab{"fatal invariant failed: meta->heap_mark() == id_"};

// A remove of a slab below the root of one heap from a second heap would cut
// the slab out of the first tree and meld its children into the second, so
// each heap would hold a part of the other.  The mark names the heap of the
// slab, so the remove ends the process in a child, before a link changes.
// The lone root of the first heap ends the process the same way.
void remove_from_another_heap_ends_the_process(TestRunnerCtx const& test, Records const& state) {
    ::fixy::check::expect_dies(
        test,
        [&state] noexcept {
            alloc::SlabHeap first{kFirstHeap};
            alloc::SlabHeap second{kSecondHeap};
            first.insert(state.records, detached_at(state, 7));
            first.insert(state.records, detached_at(state, 9));
            second.insert(state.records, detached_at(state, 11));
            remove_at(second, state, 9);
        },
        kForeignSlab);
    ::fixy::check::expect_dies(
        test,
        [&state] noexcept {
            alloc::SlabHeap first{kFirstHeap};
            alloc::SlabHeap second{kSecondHeap};
            first.insert(state.records, detached_at(state, 7));
            second.insert(state.records, detached_at(state, 11));
            remove_at(second, state, 7);
        },
        kForeignSlab);
    pass(test, "  remove_from_another_heap_ends_the_process: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    Records const state = start_records();
    removal_of_each_place(test, state);
    slab_of_a_heap_enters_no_second_heap(test, state);
    remove_from_another_heap_ends_the_process(test, state);
    sequence_follows_the_oracle(test, state);
    pass(test, "test_alloc_slab_heap: PASSED\n");
    return 0;
}
