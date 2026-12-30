// Tests of foundation/core/ArenaFrame.h: the stores of a frame into the slots
// of objects and of elements of its arena, a window of a run, a follow of a
// slot, a link to a base, a frame on a Box, the parcel of an arena across two
// frames, and the holders of a run with the brand of a branded scope.

#include <foundation/core/ArenaFrame.h>

#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace fc = ::foundation::core;
using Bytes = fc::Quantity<fc::unit::Byte, std::size_t>;

// The family of the arenas of the tests.
struct[[= ::foundation::brand::arena_family_brand{}]] TestFamily final {};

// The family of the scratch arenas that hold the starts of a partition.
struct[[= ::foundation::brand::arena_family_brand{}]] ScratchFamily final {};

// An object with a link slot and a run slot of the family.
struct Node {
    std::uint32_t value = 0;
    fc::FrameLink<Node, TestFamily> next{};
    fc::FrameRunSlot<std::uint32_t const, TestFamily> items{};
};

// An element of a run with a run slot and a slot of a link of const, as a
// region holds its plan.
struct Entry {
    std::uint32_t count = 0;
    fc::FrameRunSlot<std::uint32_t const, TestFamily> items{};
    fc::FrameLink<Node const, TestFamily> owner{};
};

// An op with a set of runs: two runs that share the count of slot 0, and one
// run with the count of slot 1, as the inputs and the scalars of an op are.
struct Op {
    fc::FrameRunSetSlot<std::uint16_t, TestFamily, fc::RunOf<std::uint32_t const, 0>, fc::RunOf<std::uint64_t const, 0>,
                        fc::RunOf<std::uint32_t const, 1>>
        arrays{};
};

// An arm of a branch: a value and a link to the node that it runs.  A branch
// holds a run of arms that are not const, as a branch of the DAG does.
struct Arm {
    std::uint32_t value = 0;
    fc::FrameLink<Node, TestFamily> target{};
};

struct Branch {
    fc::FrameRunSlot<Arm, TestFamily> arms{};
};

// A base and a derived class that state the family, as the nodes of a graph
// do: each constructor takes the build key, so only an arena builds them, and
// to() of the base gives a Ref of the family.
struct Base {
    using brand_type = TestFamily;

    explicit constexpr Base(fc::ArenaBuildKey<TestFamily, Base> /*key*/) noexcept {}
    Base(Base const&) = delete("a node lives in its arena");
    Base& operator=(Base const&) = delete("a node lives in its arena");
    ~Base() = default;

    std::uint32_t depth = 0;
    fc::FrameLink<Base, TestFamily> next{};
};

struct Derived : Base {
    explicit constexpr Derived(fc::ArenaBuildKey<TestFamily, Derived> key) noexcept
        : Base{std::move(key).for_base<Base>()} {}

    std::uint32_t extra = 0;
};

inline constexpr fc::ArenaBlockSize block{Bytes{4096}};

// A store of a link and a store of a run fill the slots of an object with
// objects of the same frame.  A clear empties the link slot.
void test_store_fills_the_slots() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    std::uint32_t const total = fc::with_arena_frame(arena, [alloc](auto& frame) noexcept {
        auto const first = frame.template make<Node>(alloc);
        auto const second = frame.template make<Node>(alloc);
        second->value = 5;
        frame.store(first, &Node::next, second);
        auto items = frame.array(alloc, std::size_t{3}, std::uint32_t{7});
        frame.store(first, &Node::items, items);
        CRUCIBLE_FATAL_INVARIANT(first->next.is_some() && second->next.is_none());
        CRUCIBLE_FATAL_INVARIANT(first->items.size() == 3 && second->items.size() == 0);
        std::uint32_t sum = first->next.expect("the store linked the second node")->value;
        for (std::uint32_t const item : first->items.view()) {
            sum += item;
        }
        frame.clear(first, &Node::next);
        CRUCIBLE_FATAL_INVARIANT(first->next.is_none());
        return sum;
    });
    CRUCIBLE_FATAL_INVARIANT(total == 26);
}

// A const object gives its link and its run only as const.
void test_const_holder_reads_const() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    fc::with_arena_frame(arena, [alloc](auto& frame) noexcept {
        auto const first = frame.template make<Node>(alloc);
        auto const second = frame.template make<Node>(alloc);
        frame.store(first, &Node::next, second);
        Node const& reader = *first;
        fc::Option<fc::Ref<Node const, TestFamily>> const linked = reader.next.option();
        CRUCIBLE_FATAL_INVARIANT(linked.is_some());
        std::size_t passes = 0;
        for (fc::Ref<Node const, TestFamily> const& node : reader.next) {
            if (node->value == 0) ++passes;
        }
        CRUCIBLE_FATAL_INVARIANT(passes == 1);
    });
}

// A store fills the slots of one element of a run.  A link slot of const takes
// an object that is not const, and a window of a run slot gives a part of it.
void test_store_fills_the_slots_of_an_element() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    fc::with_arena_frame(arena, [alloc](auto& frame) noexcept {
        auto entries = frame.template build_array<Entry>(alloc, fc::ElementCount{2},
                                                         [](fc::RunStart) noexcept { return Entry{}; });
        auto const parent = frame.template make<Node>(alloc);
        parent->value = 3;
        auto parts = frame.array(alloc, std::size_t{4}, std::uint32_t{2});
        auto const second = entries.element(fc::RunStart{fc::ElementCount{1}}).expect("the run holds two entries");
        second->count = 4;
        frame.store(second, &Entry::items, parts);
        frame.store(second, &Entry::owner, parent);
        fc::View<Entry> const all = entries.view();
        Entry const& first_entry = *all.get(0).expect("the run holds two entries");
        Entry const& second_entry = *all.get(1).expect("the run holds two entries");
        CRUCIBLE_FATAL_INVARIANT(first_entry.count == 0 && first_entry.items.size() == 0);
        CRUCIBLE_FATAL_INVARIANT(second_entry.count == 4 && second_entry.items.size() == 4);
        std::uint32_t const owner_value =
            second_entry.owner.match([](fc::Ref<Node const, TestFamily> const& owner) noexcept { return owner->value; },
                                     []() noexcept { return std::uint32_t{0}; });
        CRUCIBLE_FATAL_INVARIANT(owner_value == 3);
        CRUCIBLE_FATAL_INVARIANT(second_entry.owner.is_some_and(
            [](fc::Ref<Node const, TestFamily> const& owner) noexcept { return owner->value == 3; }));
        auto const part = second_entry.items.window(fc::RunStart{fc::ElementCount{1}}, fc::ElementCount{2});
        CRUCIBLE_FATAL_INVARIANT(part.is_some());
        CRUCIBLE_FATAL_INVARIANT(entries.element(fc::RunStart{fc::ElementCount{2}}).is_none());
    });
}

// A run slot of elements that are not const takes a run of the frame, and a
// store fills the link slot of each element of that run.  The slot gives its
// elements for a write of their plain fields.
void test_store_fills_a_run_of_arms() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    std::uint32_t const total = fc::with_arena_frame(arena, [alloc](auto& frame) noexcept {
        auto const branch = frame.template make<Branch>(alloc);
        auto const target = frame.template make<Node>(alloc);
        target->value = 10;
        auto arms =
            frame.template build_array<Arm>(alloc, fc::ElementCount{2}, [](fc::RunStart) noexcept { return Arm{}; });
        auto const second = arms.element(fc::RunStart{fc::ElementCount{1}}).expect("the run holds two arms");
        frame.store(second, &Arm::target, target);
        frame.store(branch, &Branch::arms, arms);
        std::uint32_t sum = 0;
        for (Arm& arm : branch->arms.view()) {
            arm.value = 1;
            for (fc::Ref<Node, TestFamily> const& node : arm.target) {
                sum += node->value;
            }
        }
        for (Arm const& arm : branch->arms.view()) {
            sum += arm.value;
        }
        return sum;
    });
    CRUCIBLE_FATAL_INVARIANT(total == 12);
}

// A path with no elements for a run names the run with keep_runs.  The call writes
// nothing, so the run keeps what it had: no element in a new object, and its elements in
// an object with a store before the call.
void test_keep_runs_leaves_a_run_as_it_is() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    fc::with_arena_frame(arena, [alloc](auto& frame) noexcept -> void {
        auto const op = frame.template make<Op>(alloc);
        auto metas = frame.array(alloc, std::size_t{3}, std::uint32_t{4});
        auto slots = frame.array(alloc, std::size_t{3}, std::uint64_t{9});
        auto const stored_tensors = frame.template store_runs<0, 0, 1>(op, &Op::arrays, metas, slots);
        auto const kept_scalars = frame.template keep_runs<2>(op, &Op::arrays);
        decltype(Op::arrays)::require_each_run(stored_tensors, kept_scalars);
        CRUCIBLE_FATAL_INVARIANT(op->arrays.template count<1>() == 0 && op->arrays.template view<2>().size() == 0);
        static_cast<void>(frame.template keep_runs<0, 1>(op, &Op::arrays));
        CRUCIBLE_FATAL_INVARIANT(op->arrays.template count<0>() == 3 && op->arrays.template has_run<0>());
    });
}

// A store of runs fills one slot of counts of a set of runs and each run of
// that slot, and leaves the other slot as it was.
void test_store_runs_fills_a_set_of_runs() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    std::uint64_t const total = fc::with_arena_frame(arena, [alloc](auto& frame) noexcept {
        auto const op = frame.template make<Op>(alloc);
        auto metas = frame.array(alloc, std::size_t{3}, std::uint32_t{4});
        auto slots = frame.array(alloc, std::size_t{3}, std::uint64_t{9});
        auto const stored_tensors = frame.template store_runs<0, 0, 1>(op, &Op::arrays, metas, slots);
        CRUCIBLE_FATAL_INVARIANT(op->arrays.template count<0>() == 3 && op->arrays.template count<1>() == 0);
        CRUCIBLE_FATAL_INVARIANT(op->arrays.template has_run<0>() && op->arrays.template has_run<2>());
        auto scalars = frame.array(alloc, std::size_t{2}, std::uint32_t{1});
        auto const stored_scalars = frame.template store_runs<1, 2>(op, &Op::arrays, scalars);
        // The two stores filled the three runs, so the check of the compiler passes.
        decltype(Op::arrays)::require_each_run(stored_tensors, stored_scalars);
        std::uint64_t sum = 0;
        for (std::uint32_t const meta : op->arrays.template view<0>()) {
            sum += meta;
        }
        for (std::uint64_t const slot : op->arrays.template view<1>()) {
            sum += slot;
        }
        for (std::uint32_t const scalar : op->arrays.template view<2>()) {
            sum += scalar;
        }
        return sum;
    });
    CRUCIBLE_FATAL_INVARIANT(total == 41);
}

// A window of a run of the frame is a run of the same frame, so a store puts
// it in a slot.  A window past the end of the run gives no run, and a const
// run gives a window of const elements.
void test_window_gives_a_part_of_a_run() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    std::uint32_t const total = fc::with_arena_frame(arena, [alloc](auto& frame) noexcept {
        auto const node = frame.template make<Node>(alloc);
        auto items = frame.template build_array<std::uint32_t>(
            alloc, fc::ElementCount{5}, [](fc::RunStart at) noexcept { return std::uint32_t{1} << at.value().raw(); });
        auto part =
            items.window(fc::RunStart{fc::ElementCount{1}}, fc::ElementCount{3}).expect("the run holds five items");
        frame.store(node, &Node::items, part);
        CRUCIBLE_FATAL_INVARIANT(items.window(fc::RunStart{fc::ElementCount{3}}, fc::ElementCount{3}).is_none());
        auto const& reader = items;
        auto const tail =
            reader.window(fc::RunStart{fc::ElementCount{4}}, fc::ElementCount{1}).expect("the run holds five items");
        std::uint32_t sum = 0;
        for (std::uint32_t const item : node->items.view()) {
            sum += item;
        }
        for (std::uint32_t const item : tail.view()) {
            sum += item;
        }
        return sum;
    });
    CRUCIBLE_FATAL_INVARIANT(total == 2 + 4 + 8 + 16);
}

// A follow gives the object of a link slot of a holder of the frame as a
// FrameRef of the frame, so a walk in the frame stores the object that it
// reached.  An empty slot gives no value, and a slot of const gives a FrameRef
// of const.
void test_follow_gives_the_object_of_a_slot() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    std::uint32_t const total = fc::with_arena_frame(arena, [alloc](auto& frame) noexcept {
        auto const first = frame.template make<Node>(alloc);
        auto const second = frame.template make<Node>(alloc);
        auto const third = frame.template make<Node>(alloc);
        second->value = 7;
        frame.store(first, &Node::next, second);
        CRUCIBLE_FATAL_INVARIANT(frame.follow(second, &Node::next).is_none());
        auto const reached = frame.follow(first, &Node::next).expect("the store linked the second node");
        frame.store(third, &Node::next, reached);
        auto entries = frame.template build_array<Entry>(alloc, fc::ElementCount{1},
                                                         [](fc::RunStart) noexcept { return Entry{}; });
        auto const entry = entries.element(fc::RunStart{fc::ElementCount{0}}).expect("the run holds one entry");
        frame.store(entry, &Entry::owner, reached);
        auto const owner = frame.follow(entry, &Entry::owner).expect("the store linked the owner");
        return third->next.expect("the store linked the reached node")->value + owner->value;
    });
    CRUCIBLE_FATAL_INVARIANT(total == 14);
}

// A link slot of a base takes an object of a derived class: to() of the base
// gives the Ref of the family.
void test_store_links_a_derived_object_to_a_base_slot() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    std::uint32_t const extra = fc::with_arena_frame(arena, [alloc](auto& frame) noexcept {
        auto const head = frame.template make<Base>(alloc);
        auto const tail = frame.template make<Derived>(alloc);
        tail->extra = 9;
        tail->depth = 1;
        frame.store(head, &Base::next, tail);
        frame.store(tail, &Base::next, head);
        Base const& linked = *head->next.expect("the store linked the derived node");
        CRUCIBLE_FATAL_INVARIANT(linked.depth == 1 && tail->next.is_some());
        return tail->extra;
    });
    CRUCIBLE_FATAL_INVARIANT(extra == 9);
}

// A FrameRef of a derived object converts to a FrameRef of its base of the
// family.  The FrameRef of the base names the same object, and a store takes
// it as it takes the derived FrameRef.
void test_frame_ref_converts_to_a_base() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    std::uint32_t const extra = fc::with_arena_frame(arena, [alloc](auto& frame) noexcept {
        auto const head = frame.template make<Base>(alloc);
        auto const tail = frame.template make<Derived>(alloc);
        tail->extra = 3;
        std::remove_const_t<decltype(head)> const up = tail;
        Base& tail_base = *tail;
        CRUCIBLE_FATAL_INVARIANT(fc::same_object(up.weaken(), fc::to(tail_base)));
        frame.store(head, &Base::next, up);
        CRUCIBLE_FATAL_INVARIANT(head->next.is_some());
        return tail->extra;
    });
    CRUCIBLE_FATAL_INVARIANT(extra == 3);
}

// A frame on the arena of a Box takes the Box by move and gives it back, with
// the value of the body.
void test_frame_on_a_box_gives_the_box_back() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::Box<fc::BumpArena<TestFamily>> boxed = fc::mint_box<fc::BumpArena<TestFamily>>(alloc, Bytes{4096});
    auto back = fc::with_arena_frame(std::move(boxed), [alloc](auto& frame) noexcept {
        auto const first = frame.template make<Node>(alloc);
        auto const second = frame.template make<Node>(alloc);
        frame.store(first, &Node::next, second);
        return first.weaken();
    });
    fc::Ref<Node, TestFamily> const first = back.at(fc::index<0>());
    CRUCIBLE_FATAL_INVARIANT(first->next.is_some() && first->value == 0);
    fc::Box<fc::BumpArena<TestFamily>> again = std::move(back.at(fc::index<1>()));
    fc::Box<fc::BumpArena<TestFamily>> kept = fc::with_arena_frame(std::move(again), [](auto& /*frame*/) noexcept {});
    static_cast<void>(kept);
}

// A parcel carries the Box of an arena and the runs that a frame on it sealed.
// A frame on the parcel gives each run back as a run of the new frame, and the
// door gives the parcel back.
void test_parcel_carries_its_runs_to_a_second_frame() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::Box<fc::BumpArena<TestFamily>> boxed = fc::mint_box<fc::BumpArena<TestFamily>>(alloc, Bytes{4096});
    auto parcel = fc::mint_arena_parcel(std::move(boxed), [alloc](auto& frame) noexcept {
        auto items = frame.array(alloc, std::size_t{4}, std::uint32_t{5});
        auto marks = frame.array(alloc, std::size_t{2}, std::uint32_t{1});
        return frame.seal(items, marks);
    });
    CRUCIBLE_FATAL_INVARIANT(parcel.template view<0>().size() == 4 && parcel.template view<1>().size() == 2);
    // The two runs fit in the first block of the arena, so the parcel holds
    // one block.
    CRUCIBLE_FATAL_INVARIANT(parcel.retained_bytes() == 4096);
    // A holder with an empty state, such as a built region, keeps the parcel in
    // an Option.
    fc::Option<decltype(parcel)> held = fc::Option<decltype(parcel)>::some(std::move(parcel));
    CRUCIBLE_FATAL_INVARIANT(held.is_some());
    auto moved = std::move(held).expect("the Option holds the parcel");
    auto back = fc::with_arena_frame(std::move(moved), [alloc](auto& frame, auto& items, auto& marks) noexcept {
        auto const node = frame.template make<Node>(alloc);
        frame.store(node, &Node::items, items);
        std::uint32_t sum = 0;
        for (std::uint32_t const item : node->items.view()) {
            sum += item;
        }
        return sum + static_cast<std::uint32_t>(marks.size());
    });
    CRUCIBLE_FATAL_INVARIANT(back.at(fc::index<0>()) == 22);
    CRUCIBLE_FATAL_INVARIANT(back.at(fc::index<1>()).template view<0>().size() == 4);
    // The node of the second frame fits in the same block.
    CRUCIBLE_FATAL_INVARIANT(back.at(fc::index<1>()).retained_bytes() == 4096);
}

// parallel() gives the run with the brand of a branded scope of the same
// count, and refuses a scope of another count.  Each index of the scope gives
// the holder of the element at that index with no check, and a store through
// the holder fills the slot of that element.
void test_parallel_gives_the_holders_of_a_scope() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    fc::FixedArray<std::uint32_t, 3> const counts{1u, 2u, 3u};
    std::uint32_t const total = fc::mint_branded_scope(counts.view(), [alloc, &arena](auto scope) noexcept {
        return fc::with_arena_frame(arena, [alloc, scope](auto& frame) noexcept {
            auto entries = frame.template build_array<Entry>(alloc, fc::ElementCount{3},
                                                             [](fc::RunStart) noexcept { return Entry{}; });
            auto shorter = frame.template build_array<Entry>(alloc, fc::ElementCount{2},
                                                             [](fc::RunStart) noexcept { return Entry{}; });
            CRUCIBLE_FATAL_INVARIANT(shorter.parallel(scope).is_none());
            auto const branded = entries.parallel(scope).expect("the run holds one entry for each count");
            for (auto const index : scope.indices()) {
                auto const holder = branded.element(index);
                holder->count = scope.at(index);
                frame.store(holder, &Entry::items, frame.array(alloc, std::size_t{scope.at(index)}, std::uint32_t{7}));
            }
            std::uint32_t sum = 0;
            for (Entry const& entry : entries.view()) {
                CRUCIBLE_FATAL_INVARIANT(entry.items.size() == entry.count);
                sum += entry.count;
            }
            return sum;
        });
    });
    CRUCIBLE_FATAL_INVARIANT(total == 6);
}

// A plan of one shape cuts a run into the part of each index of a scope, in
// the order of the indexes.  Each part holds the count of its index, an index
// of no count gives an empty part, and a write through a part writes the run.
// The mint of the plan calls the counter one time for each index, in order.
void test_partition_gives_the_part_of_each_index() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    fc::BumpArena<ScratchFamily> scratch = fc::mint_bump_arena<ScratchFamily>(block);
    fc::FixedArray<std::uint32_t, 3> const counts{2u, 0u, 3u};
    std::uint32_t const total = fc::mint_branded_scope(counts.view(), [alloc, &arena, &scratch](auto scope) noexcept {
        std::uint32_t calls = 0;
        auto plan = fc::mint_partition_plan<fc::PartShape<0>>(
                        scope,
                        [scope, &calls](auto index) noexcept {
                            calls = calls * 10 + static_cast<std::uint32_t>(index.raw()) + 1;
                            return fc::ElementCount{scope.at(index)};
                        },
                        alloc, scratch)
                        .expect("the plan of three indexes fits in a View");
        CRUCIBLE_FATAL_INVARIANT(calls == 123);
        return fc::with_arena_frame(arena, [alloc, scope, &plan](auto& frame) noexcept {
            auto items =
                frame.template build_array<std::uint32_t>(alloc, fc::ElementCount{5}, [](fc::RunStart at) noexcept {
                    return static_cast<std::uint32_t>(at.value().raw());
                });
            auto partition =
                fc::mint_frame_partition<fc::RunShapes<0>>(plan, items).expect("the run holds the total of its shape");
            std::uint32_t sum = 0;
            for (auto const index : scope.indices()) {
                auto parts = partition.parts(index);
                auto part = parts.at(fc::index<0>()).at(fc::index<0>());
                CRUCIBLE_FATAL_INVARIANT(part.size() == scope.at(index));
                for (std::uint32_t& item : part.view()) {
                    item += 10;
                    sum += item;
                }
            }
            // The parts are the first two items and then the last three, so
            // the first item of the last part is the item at position 2.
            bool const is_last_part_at_two = scope.index(2).match(
                [&partition](auto index) noexcept {
                    auto parts = partition.parts(index);
                    auto last = parts.at(fc::index<0>()).at(fc::index<0>());
                    return last.view().first().is_some_and([](auto const& first) noexcept { return *first == 12; });
                },
                [] noexcept { return false; });
            CRUCIBLE_FATAL_INVARIANT(is_last_part_at_two);
            return sum;
        });
    });
    CRUCIBLE_FATAL_INVARIANT(total == 0 + 1 + 2 + 3 + 4 + 5 * 10);
}

// A plan of two shapes cuts two runs: the first run takes the two counts of
// each index in their order, as the inputs and the outputs of an op, and the
// second run takes the first count only.  The parts of one count in the two
// runs have one size.
void test_partition_gives_the_parts_of_each_run() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    fc::BumpArena<ScratchFamily> scratch = fc::mint_bump_arena<ScratchFamily>(block);
    fc::FixedArray<std::uint32_t, 3> const counts{2u, 0u, 3u};
    bool const is_in_order = fc::mint_branded_scope(counts.view(), [alloc, &arena, &scratch](auto scope) noexcept {
        auto plan = fc::mint_partition_plan<fc::PartShape<0, 1>, fc::PartShape<0>>(
                        scope,
                        [scope](auto index) noexcept {
                            return fc::Record<fc::ElementCount, fc::ElementCount>{fc::ElementCount{scope.at(index)},
                                                                                  fc::ElementCount{1}};
                        },
                        alloc, scratch)
                        .expect("the plan of three indexes fits in a View");
        return fc::with_arena_frame(arena, [alloc, scope, &plan](auto& frame) noexcept {
            auto items =
                frame.template build_array<std::uint32_t>(alloc, fc::ElementCount{8}, [](fc::RunStart at) noexcept {
                    return static_cast<std::uint32_t>(at.value().raw());
                });
            auto marks = frame.array(alloc, std::size_t{5}, std::uint64_t{7});
            auto partition = fc::mint_frame_partition<fc::RunShapes<0, 1>>(plan, items, marks)
                                 .expect("each run holds the total of its shape");
            std::uint32_t next = 0;
            bool is_next = true;
            for (auto const index : scope.indices()) {
                auto parts = partition.parts(index);
                auto& item_parts = parts.at(fc::index<0>());
                auto first = item_parts.at(fc::index<0>());
                auto second = item_parts.at(fc::index<1>());
                auto mark = parts.at(fc::index<1>()).at(fc::index<0>());
                is_next =
                    is_next && first.size() == scope.at(index) && second.size() == 1 && mark.size() == first.size();
                for (std::uint32_t const item : first.view()) {
                    is_next = is_next && item == next++;
                }
                for (std::uint32_t const item : second.view()) {
                    is_next = is_next && item == next++;
                }
            }
            return is_next && next == 8;
        });
    });
    CRUCIBLE_FATAL_INVARIANT(is_in_order);
}

// The mint of a partition gives no partition when a run does not hold the
// total of its shape: a run with an element past the parts, and a run too
// short for them.
void test_partition_refuses_counts_of_another_sum() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    fc::BumpArena<ScratchFamily> scratch = fc::mint_bump_arena<ScratchFamily>(block);
    fc::FixedArray<std::uint32_t, 3> const counts{2u, 0u, 3u};
    bool const is_refused = fc::mint_branded_scope(counts.view(), [alloc, &arena, &scratch](auto scope) noexcept {
        auto const count_of = [scope](auto index) noexcept { return fc::ElementCount{scope.at(index)}; };
        auto plan = fc::mint_partition_plan<fc::PartShape<0>>(scope, count_of, alloc, scratch)
                        .expect("the plan of three indexes fits in a View");
        return fc::with_arena_frame(arena, [alloc, &plan](auto& frame) noexcept {
            auto longer = frame.array(alloc, std::size_t{6}, std::uint32_t{0});
            auto shorter = frame.array(alloc, std::size_t{4}, std::uint32_t{0});
            auto exact = frame.array(alloc, std::size_t{5}, std::uint32_t{0});
            return fc::mint_frame_partition<fc::RunShapes<0>>(plan, longer).is_none()
                && fc::mint_frame_partition<fc::RunShapes<0>>(plan, shorter).is_none()
                && fc::mint_frame_partition<fc::RunShapes<0, 0>>(plan, exact, longer).is_none()
                && fc::mint_frame_partition<fc::RunShapes<0>>(plan, exact).is_some();
        });
    });
    CRUCIBLE_FATAL_INVARIANT(is_refused);
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    static_cast<void>(test);
    test_store_fills_the_slots();
    test_const_holder_reads_const();
    test_store_fills_the_slots_of_an_element();
    test_store_fills_a_run_of_arms();
    test_store_runs_fills_a_set_of_runs();
    test_keep_runs_leaves_a_run_as_it_is();
    test_window_gives_a_part_of_a_run();
    test_follow_gives_the_object_of_a_slot();
    test_store_links_a_derived_object_to_a_base_slot();
    test_frame_ref_converts_to_a_base();
    test_frame_on_a_box_gives_the_box_back();
    test_parcel_carries_its_runs_to_a_second_frame();
    test_parallel_gives_the_holders_of_a_scope();
    test_partition_gives_the_part_of_each_index();
    test_partition_gives_the_parts_of_each_run();
    test_partition_refuses_counts_of_another_sum();
    return 0;
}
