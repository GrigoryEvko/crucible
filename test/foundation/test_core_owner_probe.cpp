// The probe of the owners of the base under the hazards of a move.
//
// Each owner of heap storage gives its storage to the target of a move and
// leaves the source empty.  The probe runs each owner through these hazards
// under the address sanitizer of the default preset:
//
//   self-move     a move of an owner into itself keeps the value
//   child move    the source lives in an element that the target owns, as
//                 in head = move(head->next).  The target must take the
//                 source before it ends its old value, because the end of
//                 the old value ends the source
//   moved-from    the source is empty after a move.  A new value in the
//                 source ends nothing of the target, and the end of each
//                 owner releases its storage one time.  The probe reads no
//                 moved-from owner, because the rule use-after-move refuses
//                 such a read
//   linear        an owner of a linear element is linear, so the rule
//                 must-consume refuses its drop, and it has no move
//                 assignment, because the assignment drops the elements of
//                 the target
//   empty         a door of a moved-from owner gives an empty answer, or it
//                 ends the process through fatal().  No door reads through
//                 the null address of the empty state.  The probe reaches the
//                 moved-from owner through a reference, which the rule
//                 use-after-move does not read
//
// An owner with no element has no child move and no linear hazard.  A Box is
// an owner of one element, its payload.  A Hole
// has no self-move, because the rule must-consume refuses an assignment over
// a live Hole.  The count live_nodes holds the number of live nodes, so a
// lost tail or a second end shows as a wrong count.
//
// Roster
// Each owner keeps its fields in a state with the marker of the core of
// foundation/core/Owner.h, in the home of its layer: detail::owner of
// foundation::core, or fixy::detail::owner.  count_owner_roster_gaps
// compares the two homes with the owners of the probes below.  An owner
// with a state outside the two homes is stale.  Each state needs exactly
// one probe, and a probe whose owner has no core, writes a move of its own,
// or repeats the state of an earlier probe is stale.  So a new owner on the
// core fails this unit until it has a probe, and a probe of an owner off the
// core fails it too.  The check file of foundation/core/Owner.h proves with
// a stand-in roster that the count can go red.
//
// What the roster cannot see: it sees only the headers that this unit
// includes, which are the headers of the probed owners.  An owner on the core
// in a header that this unit does not include stays out of the roster until
// this unit includes that header.  The core takes a state with the marker
// from each namespace, so a state outside the two homes stays out of the
// roster until a probe names its owner.  An owner that writes its own moves
// and never names the core has no state in a home, so the roster cannot see
// it at all.  The check finds such an owner only when a probe names it.

#include <fixy/OwnedRegion.h>
#include <fixy/os/OwnedMmap.h>
#include <fixy/os/OwnedThread.h>
#include <foundation/AlignedBytes.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/SwissTableBuffer.h>
#include <foundation/core/Array.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Grow.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/SegmentList.h>
#include <foundation/core/SharedArena.h>
#include <foundation/core/SlotMap.h>
#include <foundation/core/SmallList.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/GuardedRegion.h>
#include <foundation/permissions/Permission.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

#include <cstdint>
#include <utility>

namespace {

using ::foundation::AlignedBytes;
using ::foundation::SwissTableBuffer;
using ::foundation::core::Box;
using ::foundation::core::GrowText;
using ::foundation::core::HeapArray;
using ::foundation::core::HeapText;
using ::foundation::core::Hole;
using ::foundation::core::MaskedArray;
using ::foundation::core::Option;
using ::foundation::core::Ref;
using ::foundation::core::SegmentList;
using ::foundation::core::View;

constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The number of live nodes of each kind.  Each hazard ends with zero.
int live_nodes = 0;

// True when a move assignment of Owner compiles.
template <class Owner>
concept MoveAssignable = requires(Owner& target, Owner&& source) { target = static_cast<Owner&&>(source); };

// The owner that a call gives back by reference.  The rule use-after-move
// does not read through it, so the hazard empty reaches a moved-from owner.
// Each door of the hazard that ends the process runs in a child through
// expect_dies of the Check family.
template <class Owner>
[[nodiscard]] Owner& through(Owner& owner) noexcept {
    return owner;
}

// Moves the source into the target through two names.  The kind self-move of
// the rule must-consume refuses a self-move that one function names, so each
// probe reaches the self-move of an owner through this function, as an alias
// of two references reaches it in a program.
template <class Owner>
[[gnu::noinline]] void move_into(Owner& target, Owner& source) noexcept {
    target = static_cast<Owner&&>(source);
}

using ::fixy::check::expect_dies;

// ── The Owner of a core ─────────────────────────────────────────────────

// The core of an owner and its state, by deduction from the public base of
// the owner.  The functions have no body: only decltype reads them.
template <class State, class Owner>
::foundation::core::OwnerCore<State, Owner> const&
core_of(::foundation::core::OwnerCore<State, Owner> const& core) noexcept;
template <class State, class Owner>
State state_of(::foundation::core::OwnerCore<State, Owner> const& core) noexcept;

// A Box for the deduction, with no body.
template <class T>
Box<T> const& some_box() noexcept;

// The positive control of the fixtures neg_core_owner_core_thief_*: a unit
// outside the base deduces the core of a Box and its state.  The core names
// the Box as its Owner, so the deduction gives no core to a different class:
// a class outside the base that names itself as Owner is no Owner of the
// base, and a class on the core of the Box is no friend of it.
using BoxCore = std::remove_cvref_t<decltype(core_of(some_box<int>()))>;
static_assert(std::is_base_of_v<BoxCore, Box<int>>);
static_assert(std::is_same_v<BoxCore, ::foundation::core::OwnerCore<decltype(state_of(some_box<int>())), Box<int>>>);
static_assert(::foundation::core::OwnerOfTheBase<Box<int>> && ::foundation::core::OwnerOfTheBase<AlignedBytes<64>>);
static_assert(!std::is_default_constructible_v<BoxCore> && !std::is_destructible_v<BoxCore>);

// Each of these owners is its core and nothing more, so its move runs no code of
// a caller.  A class that holds an owner is no such owner.
struct HolderOfABox final {
    Box<int> held;
};
static_assert(::foundation::core::BareOwner<Box<int>> && ::foundation::core::BareOwner<HeapArray<int>>);
static_assert(::foundation::core::BareOwner<MaskedArray<int>> && ::foundation::core::BareOwner<SegmentList<int>>);
static_assert(::foundation::core::BareOwner<GrowText> && ::foundation::core::BareOwner<HeapText>);
static_assert(::foundation::core::BareOwner<AlignedBytes<64>>);
static_assert(!::foundation::core::BareOwner<HolderOfABox> && !::foundation::core::BareOwner<Option<Box<int>>>);

// The end of an owner of words runs no code of a caller, and neither does the end of
// an owner of such owners, or of a class that holds them.  The end of a class that
// writes it runs code, and so does the end of an owner of such a class.
struct HolderWithEnd final {
    Box<int> held;
    HolderWithEnd() noexcept = default;
    HolderWithEnd(HolderWithEnd&&) noexcept = default;
    ~HolderWithEnd() {}
};
static_assert(!::foundation::core::EndRunsCode<Box<int>> && !::foundation::core::EndRunsCode<HeapArray<int>>);
static_assert(!::foundation::core::EndRunsCode<GrowText> && !::foundation::core::EndRunsCode<AlignedBytes<64>>);
static_assert(!::foundation::core::EndRunsCode<Box<Box<int>>> && !::foundation::core::EndRunsCode<HeapArray<Box<int>>>);
static_assert(!::foundation::core::EndRunsCode<HolderOfABox> && !::foundation::core::EndRunsCode<Box<HolderOfABox>>);
static_assert(::foundation::core::EndRunsCode<HolderWithEnd> && ::foundation::core::EndRunsCode<Box<HolderWithEnd>>);
static_assert(!::foundation::core::MoveRunsCode<Box<Box<int>>> && !::foundation::core::MoveRunsCode<HolderOfABox>);
static_assert(!::foundation::core::MoveRunsCode<Box<HolderWithEnd>> && ::foundation::core::MoveRunsCode<HolderWithEnd>);

// ── The chain of Boxes ──────────────────────────────────────────────────

struct BoxNode;

// The brand of the link of a node.  to() of a branded object takes the brand
// of the object, so the probe names the Ref type of a link.
struct NextLinkBrand final {};

// The link of a node to the next node.  It lives in the Option of the node,
// and the probe reaches its Box through a Ref of the link.
struct NextLink {
    using brand_type = NextLinkBrand;
    Box<BoxNode> box;
};

// A node of a chain: it holds the link to the next node, or none.
struct BoxNode {
    Option<NextLink> next{};
    int label = 0;

    explicit BoxNode(int value) noexcept;
    BoxNode(int value, NextLink link) noexcept;
    BoxNode(BoxNode const&) = delete("a node of the probe has one identity");
    BoxNode& operator=(BoxNode const&) = delete("a node of the probe has one identity");
    ~BoxNode();
};

BoxNode::BoxNode(int value) noexcept : label{value} { ++live_nodes; }

BoxNode::BoxNode(int value, NextLink link) noexcept : next{::foundation::core::some(std::move(link))}, label{value} {
    ++live_nodes;
}

BoxNode::~BoxNode() { --live_nodes; }

// The chain of the nodes from first to last, each node with the label of
// its place.  Each node gets its link when it is made, so no frame arm writes
// a Box of a node.  Complexity: O(last - first).
Box<BoxNode> make_chain(int first, int last) {
    if (first < last) {
        return ::foundation::core::mint_box<BoxNode>(kAlloc, first, NextLink{make_chain(first + 1, last)});
    }
    return ::foundation::core::mint_box<BoxNode>(kAlloc, first);
}

// The label of the node of a Box, in the read frame of the Box.
[[nodiscard]] int label_in(Box<BoxNode> const& node) noexcept {
    return ::foundation::core::with_view(node, [](BoxNode const& held) noexcept { return held.label; });
}

struct BoxProbe {
    using Owner = Box<BoxNode>;

    static void self_move() {
        {
            Box<BoxNode> head = make_chain(1, 3);
            move_into(head, head);
            CRUCIBLE_FATAL_INVARIANT(live_nodes == 3);
            CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[box-self-move](moved-use): a move of an object into itself through two names keeps the object")
            CRUCIBLE_FATAL_INVARIANT(label_in(head) == 1);
            CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        }
        CRUCIBLE_FATAL_INVARIANT(live_nodes == 0);
    }

    // Child move: no door gives the next Box of a node outside a frame.  The
    // frame door of the Option of the link lends it only to its arm, and the
    // store check of the door refuses an arm that keeps a Ref of the link
    // (neg_core_box_chain_ref_kept_past_its_frame).  So head = move(next)
    // cannot name a source that head owns.
    static void child_move() {}

    // Moved-from: a new value in the source ends no node of the target.
    static void moved_from() {
        {
            Box<BoxNode> target = make_chain(1, 2);
            Box<BoxNode> source = make_chain(1, 3);
            target = static_cast<Box<BoxNode>&&>(source);
            CRUCIBLE_FATAL_INVARIANT(live_nodes == 3);
            source = make_chain(1, 1);
            CRUCIBLE_FATAL_INVARIANT(live_nodes == 4);
            Box<BoxNode> taken{static_cast<Box<BoxNode>&&>(target)};
            target = make_chain(1, 1);
            CRUCIBLE_FATAL_INVARIANT(label_in(taken) == 1);
            CRUCIBLE_FATAL_INVARIANT(live_nodes == 5);
        }
        CRUCIBLE_FATAL_INVARIANT(live_nodes == 0);
    }

    static void linear();

    // Empty: a read and a borrow of a moved-from Box read the node at the
    // address zero, in the null page, so each read faults.  Each body writes
    // the label it read, so the read stays in the code of the child.
    static void empty() {
        {
            ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
            Box<BoxNode> source = make_chain(1, 1);
            Box<BoxNode> const target{static_cast<Box<BoxNode>&&>(through(source))};
            CRUCIBLE_FATAL_INVARIANT(label_in(target) == 1);
            ::fixy::check::expect_null_read_ends(test, [&source] noexcept {
                ::foundation::core::report(::foundation::core::Sink::Err, "the read gave {}\n",
                                           label_in(through(source)));
            });
            ::fixy::check::expect_null_read_ends(test, [&source] noexcept {
                ::foundation::core::report(
                    ::foundation::core::Sink::Err, "the read gave {}\n",
                    ::foundation::core::with_view(through(source),
                                                  [](BoxNode const& node) noexcept { return node.label; }));
            });
        }
        CRUCIBLE_FATAL_INVARIANT(live_nodes == 0);
    }
};

// ── The containers of elements ─────────────────────────────────────────

struct HeapArrayTag {};
struct MaskedArrayTag {};
struct SegmentListTag {};
struct SlotMapTag {};

// The domain of the keys of the probe of a SlotMap.
struct ProbeHandleTag final {};

// The holder of the child owner of an element.  Each tag names one owner.
template <class Tag>
struct Inner;

// The brand of the Inner of a tag.  to() of a branded object takes the brand
// of the object, so the probe names the Ref type of an Inner.
template <class Tag>
struct InnerBrand final {};

// One live node: it counts itself in live_nodes from its start to its end.
// A move of a node is a copy of its count, so the count stays exact.
struct LiveNode {
    LiveNode() noexcept { ++live_nodes; }
    LiveNode(LiveNode const& /*other*/) noexcept { ++live_nodes; }
    LiveNode& operator=(LiveNode const&) = delete("a live node of the probe counts one node");
    ~LiveNode() { --live_nodes; }
};

// An element of a probed container.  It can hold an Inner, which holds a
// child owner of elements of the same type, so a move of the child into its
// parent takes a source that an element of the parent owns.  A copy holds no
// Inner, so the mint of a HeapArray can copy its fill.
template <class Tag>
struct Elem {
    Option<Box<Inner<Tag>>> inner{};
    LiveNode live{};

    Elem() noexcept = default;
    Elem(Elem const& /*other*/) noexcept {}
    Elem(Elem&&) noexcept = default;
    Elem& operator=(Elem const&) = delete("an element of the probe has one identity");
};

template <>
struct Inner<HeapArrayTag> {
    using brand_type = InnerBrand<HeapArrayTag>;
    HeapArray<Elem<HeapArrayTag>> child{};
};

// A MaskedArray has no public default constructor, so the Inner of its probe
// mints its child of one element, as the Inner of a SlotMap does.
template <>
struct Inner<MaskedArrayTag> {
    using brand_type = InnerBrand<MaskedArrayTag>;
    MaskedArray<Elem<MaskedArrayTag>> child = ::foundation::core::mint_masked_array<Elem<MaskedArrayTag>>(
        kAlloc, ::foundation::core::MaskedCount::constant<1>());
};

template <>
struct Inner<SegmentListTag> {
    using brand_type = InnerBrand<SegmentListTag>;
    SegmentList<Elem<SegmentListTag>> child{};
};

// The count of the slots of a map of the probe.
using SlotCapacity = ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>;

// The Inner of the probe of a SlotMap holds its one child map with a member
// tag, which it nests beside the map, so each holder of the probe is an
// Inner.  The rule brand-escape refuses a local of a map of a member tag, so
// the arms hold each map in an Inner.
template <>
struct Inner<SlotMapTag> {
    using brand_type = InnerBrand<SlotMapTag>;
    struct[[= ::foundation::brand::arena_member_brand{}]] ChildTag final {};
    ::foundation::core::SlotMap<Elem<SlotMapTag>, ProbeHandleTag, ChildTag> child =
        ::foundation::core::mint_member_slot_map<Elem<SlotMapTag>, ProbeHandleTag, ChildTag>(kAlloc, SlotCapacity{8});
};

// The hazards of a container of elements.  The probe derives from this
// class, and it gives the types Owner and Tag, and make(count), which builds
// an owner of count elements.  The count of each make is a power of two, as a
// MaskedArray needs.  The probe is incomplete where it names this base, so
// only the bodies read it.
template <class Probe>
struct ElementArms {
    static void self_move() {
        using Owner = Probe::Owner;
        {
            Owner held = Probe::make(2);
            move_into(held, held);
            CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[element-arms-self-move](moved-use): a move of an object into itself through two names keeps the object")
            CRUCIBLE_FATAL_INVARIANT(held.size() == 2);
            CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
            CRUCIBLE_FATAL_INVARIANT(live_nodes == 2);
        }
        CRUCIBLE_FATAL_INVARIANT(live_nodes == 0);
    }

    // Child move: no door gives a child owner that an element holds outside a
    // frame.  The element door of the owner and the frame door of the Option
    // of the Inner lend them only to their bodies, and the store check of the
    // doors refuses a body that keeps a Ref of either
    // (neg_core_heap_array_element_ref_kept_past_its_frame,
    // neg_core_masked_array_element_ref_kept_past_its_frame and
    // neg_core_option_frame_ref_kept_past_its_frame).  So parent = move(child)
    // cannot name a source that parent owns.
    static void child_move() {}

    // Moved-from: a new value in the source ends no element of the target.
    static void moved_from() {
        using Owner = Probe::Owner;
        {
            Owner target = Probe::make(1);
            Owner source = Probe::make(2);
            target = static_cast<Owner&&>(source);
            CRUCIBLE_FATAL_INVARIANT(target.size() == 2);
            CRUCIBLE_FATAL_INVARIANT(live_nodes == 2);
            source = Probe::make(1);
            CRUCIBLE_FATAL_INVARIANT(live_nodes == 3);
            Owner taken{static_cast<Owner&&>(target)};
            target = Probe::make(1);
            CRUCIBLE_FATAL_INVARIANT(taken.size() == 2);
            CRUCIBLE_FATAL_INVARIANT(live_nodes == 4);
        }
        CRUCIBLE_FATAL_INVARIANT(live_nodes == 0);
    }
};

// An element that a holder must not drop.  It moves and does not copy.  The
// linear marker needs a user-provided move assignment, and the annotation
// no_start_over_bytes refuses a lifetime start over bytes.
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] LinearElement {
    LinearElement() noexcept = default;
    LinearElement(LinearElement&&) noexcept = default;
    LinearElement& operator=(LinearElement&& /*other*/) noexcept { return *this; }
    LinearElement(LinearElement const&) = delete("a linear element of the probe does not copy");
    LinearElement& operator=(LinearElement const&) = delete("a linear element of the probe does not copy");
};

// An owner of a linear element is linear, so the rule must-consume refuses
// its drop, and it has no move assignment.  The trait reads the owner where
// the element is complete.
template <class Owner>
[[nodiscard]] constexpr bool keeps_its_linear_element() noexcept {
    return ::foundation::linear::is_linear_v<Owner> && !MoveAssignable<Owner>;
}

// Linear: a Box of a linear payload is linear and has no move assignment.
void BoxProbe::linear() {
    CRUCIBLE_FATAL_INVARIANT(keeps_its_linear_element<Box<LinearElement>>());
    CRUCIBLE_FATAL_INVARIANT(!::foundation::linear::is_linear_v<Box<BoxNode>>);
}

struct HeapArrayProbe : ElementArms<HeapArrayProbe> {
    using Tag = HeapArrayTag;
    using Owner = HeapArray<Elem<Tag>>;

    static Owner make(unsigned count) {
        return ::foundation::core::mint_heap_array(
            kAlloc, ::foundation::core::HeapCount<Elem<Tag>>::expect_fits(count, "the count of the test fits a layout"),
            Elem<Tag>{});
    }

    static void linear() { CRUCIBLE_FATAL_INVARIANT(keeps_its_linear_element<HeapArray<LinearElement>>()); }

    // Empty: a moved-from HeapArray gives no element and an empty View.
    static void empty() {
        {
            Owner source = make(2);
            Owner const target{static_cast<Owner&&>(through(source))};
            CRUCIBLE_FATAL_INVARIANT(target.size() == 2);
            CRUCIBLE_FATAL_INVARIANT(through(source).size() == 0);
            CRUCIBLE_FATAL_INVARIANT(through(source).view().size() == 0);
            CRUCIBLE_FATAL_INVARIANT(through(source).get(0).is_none());
        }
        CRUCIBLE_FATAL_INVARIANT(live_nodes == 0);
    }
};

struct MaskedArrayProbe : ElementArms<MaskedArrayProbe> {
    using Tag = MaskedArrayTag;
    using Owner = MaskedArray<Elem<Tag>>;

    static Owner make(unsigned count) {
        return ::foundation::core::mint_masked_array<Elem<Tag>>(
            kAlloc, ::foundation::core::MaskedCount::check(count).expect("the probe states a power of two"));
    }

    static void linear() { CRUCIBLE_FATAL_INVARIANT(keeps_its_linear_element<MaskedArray<LinearElement>>()); }

    // Empty: a moved-from MaskedArray has the mask zero, so an element of it,
    // at each key, is the element at the address zero, in the null page, and
    // its read faults.  Each body writes what it read, so the read stays in
    // the code of the child.  The View is empty.  The array has no public
    // default constructor, so a move is the one road to an empty array.
    static void empty() {
        static_assert(!std::is_default_constructible_v<Owner>);
        {
            ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
            Owner source = make(2);
            Owner const target{static_cast<Owner&&>(through(source))};
            CRUCIBLE_FATAL_INVARIANT(target.size() == 2);
            CRUCIBLE_FATAL_INVARIANT(through(source).view().size() == 0);
            ::fixy::check::expect_null_read_ends(test, [&source] noexcept {
                ::foundation::core::report(::foundation::core::Sink::Err, "the read gave {}\n",
                                           through(source).at_masked(1).inner.is_some() ? 1 : 0);
            });
            ::fixy::check::expect_null_read_ends(test, [&source] noexcept {
                ::foundation::core::report(::foundation::core::Sink::Err, "the read gave {}\n",
                                           through(source).at_masked(0).inner.is_some() ? 1 : 0);
            });
        }
        CRUCIBLE_FATAL_INVARIANT(live_nodes == 0);
    }
};

// A SegmentList lends only const elements, and a const element is no source of
// a move, so the child move of ElementArms has no road here either.
struct SegmentListProbe : ElementArms<SegmentListProbe> {
    using Tag = SegmentListTag;
    using Owner = SegmentList<Elem<Tag>>;

    static Owner make(unsigned count) {
        Owner list{};
        for (unsigned appended = 0; appended < count; ++appended) {
            list.append(kAlloc, Elem<Tag>{});
        }
        return list;
    }

    static void linear() { CRUCIBLE_FATAL_INVARIANT(keeps_its_linear_element<SegmentList<LinearElement>>()); }

    // Empty: a moved-from SegmentList gives no element and no segment, and an
    // append takes a new segment.
    static void empty() {
        {
            Owner source = make(2);
            Owner const target{static_cast<Owner&&>(through(source))};
            CRUCIBLE_FATAL_INVARIANT(target.size() == 2);
            CRUCIBLE_FATAL_INVARIANT(through(source).size() == 0 && through(source).get(0).is_none());
            CRUCIBLE_FATAL_INVARIANT(through(source).last().is_none() && through(source).segments().size() == 0);
            through(source).append(kAlloc, Elem<Tag>{});
            CRUCIBLE_FATAL_INVARIANT(through(source).size() == 1 && target.size() == 2);
        }
        CRUCIBLE_FATAL_INVARIANT(live_nodes == 0);
    }
};

// The values of a probe map: count elements in a map of eight slots.
void fill_probe_map(auto& map, unsigned count) {
    for (unsigned inserted = 0; inserted < count; ++inserted) {
        static_cast<void>(map.insert(Elem<SlotMapTag>{}).expect("the map of the probe has a free slot"));
    }
}

// Each arm of the probe of a SlotMap holds each of its maps in an Inner, the
// one class that nests the member tag of the map type.  So each map is a
// member, and no map of the member brand is a local (the rule brand-escape).
// Two Inner objects share the brand (the residual of a member brand), so a
// move between their maps compiles, as a move between two owners of one
// type of the other probes does.
struct SlotMapProbe {
    using Tag = SlotMapTag;
    using Holder = Inner<Tag>;
    using Owner = ::foundation::core::SlotMap<Elem<Tag>, ProbeHandleTag, Holder::ChildTag>;

    // A new map of eight slots for a holder.
    static Owner make() noexcept {
        return ::foundation::core::mint_member_slot_map<Elem<Tag>, ProbeHandleTag, Holder::ChildTag>(kAlloc,
                                                                                                     SlotCapacity{8});
    }

    // Self-move: a move of a map into itself keeps its values.
    static void self_move() {
        {
            Holder held{};
            fill_probe_map(held.child, 2);
            move_into(held.child, held.child);
            CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[slot-map-self-move](moved-use): a move of an object into itself through two names keeps the object")
            CRUCIBLE_FATAL_INVARIANT(held.child.size() == 2);
            CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
            CRUCIBLE_FATAL_INVARIANT(live_nodes == 2);
        }
        CRUCIBLE_FATAL_INVARIANT(live_nodes == 0);
    }

    // Child move: a value of the map holds its Inner in an Option, and no door
    // gives that Inner outside the frame door of the Option.  The store check
    // of the door refuses an arm that keeps a Ref of it
    // (neg_core_option_frame_ref_kept_past_its_frame).  So parent.child =
    // move(child) cannot name a source that the parent map owns.
    static void child_move() {}

    // Moved-from: a new value in the source ends no value of the target.
    static void moved_from() {
        {
            Holder target{};
            Holder source{};
            fill_probe_map(target.child, 1);
            fill_probe_map(source.child, 2);
            target.child = static_cast<Owner&&>(source.child);
            CRUCIBLE_FATAL_INVARIANT(target.child.size() == 2);
            CRUCIBLE_FATAL_INVARIANT(live_nodes == 2);
            source.child = make();
            fill_probe_map(source.child, 1);
            CRUCIBLE_FATAL_INVARIANT(live_nodes == 3);
            Holder taken{};
            taken.child = static_cast<Owner&&>(target.child);
            target.child = make();
            fill_probe_map(target.child, 1);
            CRUCIBLE_FATAL_INVARIANT(taken.child.size() == 2);
            CRUCIBLE_FATAL_INVARIANT(live_nodes == 4);
        }
        CRUCIBLE_FATAL_INVARIANT(live_nodes == 0);
    }

    static void linear() {
        using LinearOwner = ::foundation::core::SlotMap<LinearElement, ProbeHandleTag, Holder::ChildTag>;
        CRUCIBLE_FATAL_INVARIANT(keeps_its_linear_element<LinearOwner>());
    }

    // Empty: a moved-from SlotMap holds no slot: a read of a key finds no
    // value, its walk gives nothing, and an insert gives Full.
    static void empty() {
        {
            Holder source{};
            fill_probe_map(source.child, 2);
            using Word = Owner::key_type::word_type;
            Owner::key_type const first =
                source.child.admit(Word{std::uint64_t{1} << 32}).expect("the first slot of the map holds a value");
            Owner::key_type const second = source.child.admit(Word{(std::uint64_t{1} << 32) | 1u})
                                               .expect("the second slot of the map holds a value");
            Holder target{};
            target.child = static_cast<Owner&&>(through(source.child));
            CRUCIBLE_FATAL_INVARIANT(target.child.size() == 2 && target.child.get(first).is_some());
            CRUCIBLE_FATAL_INVARIANT(target.child.get(second).is_some());
            CRUCIBLE_FATAL_INVARIANT(through(source.child).size() == 0 && through(source.child).capacity().raw() == 0);
            // The source has no slots and the identity of no slots.  A key
            // holds the identity of the slots of the target, so the source
            // reads no generation for it, also not for the index 1.
            CRUCIBLE_FATAL_INVARIANT(through(source.child).get(first).is_none());
            CRUCIBLE_FATAL_INVARIANT(through(source.child).get(second).is_none());
            CRUCIBLE_FATAL_INVARIANT(through(source.child).remove(second).is_none());
            CRUCIBLE_FATAL_INVARIANT(through(source.child).admit(second.word()).is_none());
            std::size_t walked = 0;
            through(source.child).for_each_key([&walked](auto /*key*/) noexcept { ++walked; });
            CRUCIBLE_FATAL_INVARIANT(walked == 0);
            CRUCIBLE_FATAL_INVARIANT(through(source.child).insert(Elem<Tag>{}).is_err());
        }
        CRUCIBLE_FATAL_INVARIANT(live_nodes == 0);
    }
};

// ── The owners with no element ──────────────────────────────────────────

// A Hole is linear, and the rule must-consume refuses an assignment over a
// live Hole, because the assignment drops the storage that it holds.  So the
// probe has no self-move of a Hole, and it moves a Hole only into a
// moved-from Hole.  The other owners run the self-move of the same core.
struct HoleProbe {
    using Owner = Hole<16, 8>;

    static void self_move() {}

    static void child_move() {}

    // Moved-from: new storage in the source is a second allocation, and the
    // ASan run finds a second release if the source kept the first one.
    static void moved_from() {
        Owner source = ::foundation::core::mint_hole<16, 8>(kAlloc);
        Owner target{static_cast<Owner&&>(source)};
        source = ::foundation::core::mint_hole<16, 8>(kAlloc);
        static_cast<Owner&&>(source).consume();
        static_cast<Owner&&>(target).consume();
    }

    static void linear() {}

    // Empty: a consume of a moved-from Hole finds no storage and gives nothing
    // back, so the storage of the target stays with the target.  The test
    // reaches the spent Hole through a Ref of it.  The rule view-escape
    // refuses a use of that Ref after the move, so the test reads it in an
    // opt-out region of the class PROBE.
    static void empty() {
        Owner source = ::foundation::core::mint_hole<16, 8>(kAlloc);
        auto const spent = ::foundation::core::to(source);
        Owner target{static_cast<Owner&&>(source)};
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[death-consumes-moved](stale-borrow): a test consumes a moved-from Hole through a Ref of it")
        static_cast<Owner&&>(*spent).consume();
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        static_cast<Owner&&>(target).consume();
    }
};

struct GrowTextProbe {
    using Owner = GrowText;

    static Owner make(char character) {
        Owner text = ::foundation::core::mint_grow_text(4);
        text.append(kAlloc, character).expect("the text of the probe has room below its maximum");
        return text;
    }

    // The first character of a text that holds one, through the frame door
    // with_view.
    static char first_of(Owner const& text) {
        return text.with_view([](::foundation::core::TextView characters) noexcept {
            for (char const character : characters) {
                return character;
            }
            ::foundation::core::fatal("the GrowText of the probe holds no character");
        });
    }

    static void self_move() {
        Owner held = make('a');
        move_into(held, held);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[grow-text-self-move](moved-use): a move of an object into itself through two names keeps the object")
        CRUCIBLE_FATAL_INVARIANT(held.size() == 1);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }

    static void child_move() {}

    // Moved-from: a new value in the source leaves the characters of the
    // target in place, and the ASan run finds a read of freed storage if the
    // source kept them.
    static void moved_from() {
        Owner target = make('a');
        Owner source = make('b');
        target = static_cast<Owner&&>(source);
        source = make('c');
        CRUCIBLE_FATAL_INVARIANT(first_of(target) == 'b');
        Owner taken{static_cast<Owner&&>(target)};
        target = make('d');
        CRUCIBLE_FATAL_INVARIANT(first_of(taken) == 'b');
    }

    static void linear() {}

    // Empty: a moved-from GrowText gives an empty view, and an append takes
    // new storage below the maximum that the text keeps.
    static void empty() {
        Owner source = make('a');
        Owner const target{static_cast<Owner&&>(through(source))};
        CRUCIBLE_FATAL_INVARIANT(target.size() == 1);
        CRUCIBLE_FATAL_INVARIANT(through(source).with_view([](::foundation::core::TextView characters) noexcept {
            return characters.size();
        }) == 0);
        through(source).append(kAlloc, 'e').expect("a moved-from text keeps its maximum");
        CRUCIBLE_FATAL_INVARIANT(first_of(through(source)) == 'e');
    }
};

struct HeapTextProbe {
    using Owner = HeapText;

    static Owner make(char character) {
        GrowText text = ::foundation::core::mint_grow_text(4);
        text.append(kAlloc, character).expect("the text of the probe has room below its maximum");
        return ::foundation::core::freeze(static_cast<GrowText&&>(text));
    }

    // The first character of a text that holds one.
    static char first_of(Owner const& text) {
        for (char const character : text) {
            return character;
        }
        ::foundation::core::fatal("the HeapText of the probe holds no character");
    }

    static void self_move() {
        Owner held = make('a');
        move_into(held, held);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[heap-text-self-move](moved-use): a move of an object into itself through two names keeps the object")
        CRUCIBLE_FATAL_INVARIANT(held.size() == 1);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }

    static void child_move() {}

    // Moved-from: a new value in the source leaves the characters of the
    // target in place, and the ASan run finds a read of freed storage if the
    // source kept them.
    static void moved_from() {
        Owner target = make('a');
        Owner source = make('b');
        target = static_cast<Owner&&>(source);
        source = make('c');
        CRUCIBLE_FATAL_INVARIANT(first_of(target) == 'b');
        Owner taken{static_cast<Owner&&>(target)};
        target = make('d');
        CRUCIBLE_FATAL_INVARIANT(first_of(taken) == 'b');
    }

    static void linear() {}

    // Empty: a moved-from HeapText gives an empty view and no character.
    static void empty() {
        Owner source = make('a');
        Owner const target{static_cast<Owner&&>(through(source))};
        CRUCIBLE_FATAL_INVARIANT(target.size() == 1);
        CRUCIBLE_FATAL_INVARIANT(through(source).size() == 0 && through(source).view().size() == 0);
    }
};

struct AlignedBytesProbe {
    using Owner = AlignedBytes<64>;

    // A zeroed block of bytes bytes at the alignment of the owner, which the
    // probe gives as a count.
    [[nodiscard]] static Owner zeroed(std::size_t bytes) noexcept {
        return ::foundation::mint_aligned_bytes_zeroed(
            kAlloc, ::foundation::alloc::BlockBytes<64>::check(bytes).expect("the probe gives a count"));
    }

    static void self_move() {
        Owner held = zeroed(64);
        move_into(held, held);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[aligned-bytes-self-move](moved-use): a move of an object into itself through two names keeps the object")
        CRUCIBLE_FATAL_INVARIANT(held.size() == 64);
        CRUCIBLE_FATAL_INVARIANT(held.alignment() == 64);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }

    static void child_move() {}

    // Moved-from: a new block in the source is a second allocation, and the
    // ASan run finds a second release if the source kept the first one.
    static void moved_from() {
        Owner target = zeroed(32);
        Owner source = zeroed(64);
        target = static_cast<Owner&&>(source);
        source = zeroed(16);
        CRUCIBLE_FATAL_INVARIANT(target.size() == 64);
        Owner taken{static_cast<Owner&&>(target)};
        target = zeroed(16);
        CRUCIBLE_FATAL_INVARIANT(taken.size() == 64);
        CRUCIBLE_FATAL_INVARIANT(taken.alignment() == 64);
    }

    static void linear() {}

    // Empty: a moved-from AlignedBytes gives an empty View.
    static void empty() {
        Owner source = zeroed(64);
        Owner const target{static_cast<Owner&&>(through(source))};
        CRUCIBLE_FATAL_INVARIANT(target.size() == 64);
        CRUCIBLE_FATAL_INVARIANT(through(source).size() == 0);
        CRUCIBLE_FATAL_INVARIANT(through(source).view().size() == 0);
    }
};

// The owner of a block of a run-time alignment.  Each block of the probe has the
// alignment 4096, so the rounded count of the owner is not the count of the block.  A
// build with a sanitizer compares the count of the free with the one of the mint.
struct AnyAlignedBytesProbe {
    using Owner = ::foundation::AnyAlignedBytes<64>;

    [[nodiscard]] static Owner zeroed(std::size_t bytes) noexcept {
        return Owner{::foundation::mint_aligned_bytes_zeroed(
            kAlloc, ::foundation::alloc::BlockBytes<4096>::check(bytes).expect("the probe gives a count"))};
    }

    // Moves the source into the target, and gives the count of bytes of the target.
    [[nodiscard, gnu::noinline]] static std::size_t bytes_after_move(Owner& target, Owner& source) noexcept {
        target = static_cast<Owner&&>(source);
        return target.view().size();
    }

    static void self_move() {
        Owner held = zeroed(64);
        CRUCIBLE_FATAL_INVARIANT(bytes_after_move(held, held) == 64);
    }

    static void child_move() {}

    // Moved-from: a new block in the source is a second allocation, and the
    // ASan run finds a second release if the source kept the first one.
    static void moved_from() {
        Owner target = zeroed(32);
        Owner source = zeroed(64);
        target = static_cast<Owner&&>(source);
        source = zeroed(16);
        CRUCIBLE_FATAL_INVARIANT(target.view().size() == 64);
        Owner taken{static_cast<Owner&&>(target)};
        target = zeroed(16);
        CRUCIBLE_FATAL_INVARIANT(taken.view().size() == 64);
    }

    static void linear() {}

    // Empty: a moved-from owner and a new one give an empty View.
    static void empty() {
        Owner source = zeroed(64);
        Owner const target{static_cast<Owner&&>(through(source))};
        CRUCIBLE_FATAL_INVARIANT(target.view().size() == 64);
        CRUCIBLE_FATAL_INVARIANT(through(source).view().size() == 0);
        Owner const fresh{};
        CRUCIBLE_FATAL_INVARIANT(fresh.view().size() == 0);
    }
};

// A SmallList holds bytewise elements only, so no element owns a child list
// and no element is linear.  The probe runs the self-move, the moved-from
// source and the empty list, inline and on the heap.
struct SmallListProbe {
    using Owner = ::foundation::core::SmallList<std::uint64_t, 2>;
    using Maximum = ::foundation::core::Quantity<::foundation::core::unit::Element, std::size_t>;

    // A list of count elements from first: inline for a count of two or less,
    // and on the heap past it.
    static Owner make(std::uint64_t first, std::uint64_t count) {
        Owner list = ::foundation::core::mint_small_list<std::uint64_t, 2>(Maximum{16});
        for (std::uint64_t value = first; value != first + count; ++value) {
            list.append(kAlloc, value).expect("the list of the probe has room below its maximum");
        }
        return list;
    }

    // The sum of the elements, through the frame door with_view.
    static std::uint64_t sum_of(Owner const& list) {
        return list.with_view([](View<std::uint64_t const> elements) noexcept {
            std::uint64_t sum = 0;
            for (std::uint64_t const element : elements) {
                sum += element;
            }
            return sum;
        });
    }

    static void self_move() {
        Owner inline_held = make(1, 2);
        move_into(inline_held, inline_held);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[small-list-self-move](moved-use): a move of an object into itself through two names keeps the object")
        CRUCIBLE_FATAL_INVARIANT(inline_held.size() == 2 && sum_of(inline_held) == 3);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        Owner heap_held = make(1, 5);
        move_into(heap_held, heap_held);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[small-list-self-move-object](moved-use): a move of an object into itself through two names keeps the object")
        CRUCIBLE_FATAL_INVARIANT(heap_held.size() == 5 && sum_of(heap_held) == 15);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }

    static void child_move() {}

    // Moved-from: a new value in the source leaves the elements of the target
    // in place, and the ASan run finds a read of freed storage or a second
    // release if the source kept the heap storage.
    static void moved_from() {
        Owner target = make(1, 1);
        Owner source = make(10, 5);
        target = static_cast<Owner&&>(source);
        source = make(100, 4);
        CRUCIBLE_FATAL_INVARIANT(sum_of(target) == 60);
        Owner taken{static_cast<Owner&&>(target)};
        target = make(1, 2);
        CRUCIBLE_FATAL_INVARIANT(sum_of(taken) == 60 && sum_of(source) == 406);
    }

    static void linear() {}

    // Empty: a moved-from SmallList holds no element, and an append takes the
    // inline slots again below the maximum that the list keeps.
    static void empty() {
        Owner source = make(1, 5);
        Owner const target{static_cast<Owner&&>(through(source))};
        CRUCIBLE_FATAL_INVARIANT(target.size() == 5);
        CRUCIBLE_FATAL_INVARIANT(through(source).is_empty() && sum_of(through(source)) == 0);
        through(source).append(kAlloc, 7).expect("a moved-from list keeps its maximum");
        CRUCIBLE_FATAL_INVARIANT(sum_of(through(source)) == 7);
    }
};

// The domain of the ids of the probe of a HeapBitSet.
struct ProbeSlotTag final {};

struct HeapBitSetProbe {
    using Owner = ::foundation::core::HeapBitSet<ProbeSlotTag>;
    using SlotId = ::foundation::core::BitId<ProbeSlotTag>;

    // A set of count ids that holds its last id.
    static Owner make(std::uint32_t count) {
        Owner set = ::foundation::core::mint_heap_bit_set<ProbeSlotTag>(
            kAlloc, ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{count});
        set.set(SlotId{count - 1});
        return set;
    }

    static void self_move() {
        Owner held = make(70);
        move_into(held, held);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[heap-bit-set-self-move](moved-use): a move of an object into itself through two names keeps the object")
        CRUCIBLE_FATAL_INVARIANT(held.extent().raw() == 70 && held.test(SlotId{69}));
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }

    static void child_move() {}

    // Moved-from: new words in the source are a second allocation, and the
    // ASan run finds a second release if the source kept the first one.
    static void moved_from() {
        Owner target = make(8);
        Owner source = make(130);
        target = static_cast<Owner&&>(source);
        source = make(16);
        CRUCIBLE_FATAL_INVARIANT(target.extent().raw() == 130 && target.test(SlotId{129}));
        Owner taken{static_cast<Owner&&>(target)};
        target = make(16);
        CRUCIBLE_FATAL_INVARIANT(taken.size() == 1 && taken.test(SlotId{129}));
    }

    static void linear() {}

    // Empty: a moved-from HeapBitSet holds no id, its walk gives nothing, and
    // a verb with an id ends through fatal().
    static void empty() {
        ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
        Owner source = make(64);
        Owner const target{static_cast<Owner&&>(through(source))};
        CRUCIBLE_FATAL_INVARIANT(target.extent().raw() == 64);
        CRUCIBLE_FATAL_INVARIANT(through(source).extent().raw() == 0 && through(source).is_empty());
        CRUCIBLE_FATAL_INVARIANT(
            through(source).with_keys([](auto const& ids) noexcept { return ids.begin() == ids.end(); }));
        expect_dies(
            test, [&source] noexcept { static_cast<void>(through(source).test(SlotId{0})); },
            ::foundation::core::TextView{"foundation: fatal: a HeapBitSet got an id at or past the count of its mint"});
    }
};

struct SwissTableBufferProbe {
    using Owner = SwissTableBuffer<int>;

    static void self_move() {
        Owner held = Owner::allocate(kAlloc, 16);
        move_into(held, held);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[swiss-table-buffer-self-move](moved-use): a move of an object into itself through two names keeps the object")
        CRUCIBLE_FATAL_INVARIANT(held.capacity() == 16);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }

    static void child_move() {}

    // Moved-from: a new value in the source is a second allocation, and the
    // ASan run finds a second release if the source kept the first one.
    static void moved_from() {
        Owner target = Owner::allocate(kAlloc, 16);
        Owner source = Owner::allocate(kAlloc, 32);
        target = static_cast<Owner&&>(source);
        source = Owner::allocate(kAlloc, 16);
        CRUCIBLE_FATAL_INVARIANT(target.capacity() == 32);
        Owner taken{static_cast<Owner&&>(target)};
        target = Owner::allocate(kAlloc, 16);
        CRUCIBLE_FATAL_INVARIANT(taken.capacity() == 32);
    }

    static void linear() {}

    // Empty: a moved-from SwissTableBuffer has no slot and no storage.
    static void empty() {
        Owner source = Owner::allocate(kAlloc, 16);
        Owner const target{static_cast<Owner&&>(through(source))};
        CRUCIBLE_FATAL_INVARIANT(target.capacity() == 16);
        CRUCIBLE_FATAL_INVARIANT(through(source).capacity() == 0 && through(source).empty());
        CRUCIBLE_FATAL_INVARIANT(!static_cast<bool>(through(source)));
    }
};

// ── The mapping ─────────────────────────────────────────────────────────

// The tag and the brand of the mappings of the probe.
struct MappingProbeTag {
    using permission_row = ::foundation::effects::Row<>;
};
struct MappingProbeBrand {};

// The probe holds empty mappings only.  A mapping with pages comes only from
// mint_region, which gives a std::expected, and the rule quarantine counts
// each use of it in this directory.  test/fixy/test_owned_mmap.cpp moves and
// assigns mappings that hold pages, and it releases one with a leak atom.
struct OwnedMmapProbe {
    using Owner = ::fixy::OwnedMmap<MappingProbeTag, ::fixy::mmap::prot::WriteCopy, ::fixy::mmap::share::Anonymous,
                                    MappingProbeBrand>;

    static void self_move() {
        Owner held{};
        move_into(held, held);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[owned-mmap-self-move](moved-use): a move of an object into itself through two names keeps the object")
        CRUCIBLE_FATAL_INVARIANT(!held.is_mapped() && held.size() == 0);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }

    // A child move needs an OwnedMmap that lives in the pages of a mapping.
    // A View of a mapping starts the lifetime of an implicit-lifetime
    // element only, and an owner is no such element, so no door of the base
    // builds that child.
    static void child_move() {}

    static void moved_from() {
        Owner target{};
        Owner source{};
        target = static_cast<Owner&&>(source);
        source = Owner{};
        Owner taken{static_cast<Owner&&>(target)};
        CRUCIBLE_FATAL_INVARIANT(!taken.is_mapped() && taken.size() == 0);
    }

    static void linear() {}

    // Empty: a moved-from OwnedMmap holds no address, and its View is empty.
    static void empty() {
        Owner source{};
        Owner const target{static_cast<Owner&&>(through(source))};
        CRUCIBLE_FATAL_INVARIANT(!target.is_mapped());
        CRUCIBLE_FATAL_INVARIANT(!through(source).is_mapped() && through(source).size() == 0);
        CRUCIBLE_FATAL_INVARIANT(
            through(source).template view<std::byte>().expect("an empty mapping gives an empty View").size() == 0);
    }
};

// ── The guarded region ──────────────────────────────────────────────────

// Each region of the probe is a real map.  A fixed map at the address of a region is
// refused while the region lives, and it works after its end, so the probe sees each
// unmap.
struct GuardedRegionProbe {
    using Owner = ::foundation::os::GuardedRegion;
    using Address = ::foundation::os::RegionAddress;
    static constexpr ::foundation::core::ByteCount kBytes{::foundation::os::kGuardBytes};

    [[nodiscard]] static Owner map_one() {
        return ::foundation::os::map_guarded_region(kBytes).expect("the host maps a guarded region");
    }
    [[nodiscard]] static bool is_free(Address address) {
        return ::foundation::os::map_guarded_region_at(address, kBytes).is_ok();
    }

    static void self_move() {
        Address address{};
        {
            Owner held = map_one();
            address = held.address();
            move_into(held, held);
            CRUCIBLE_FATAL_INVARIANT(!is_free(address));
        }
        CRUCIBLE_FATAL_INVARIANT(is_free(address));
    }

    // A region holds bytes and no owner, so it has no child.
    static void child_move() {}

    // The assignment unmaps the old map of the target, and the source ends with nothing.
    static void moved_from() {
        Owner target = map_one();
        Address const old_address = target.address();
        Owner source = map_one();
        Address const address = source.address();
        target = static_cast<Owner&&>(source);
        CRUCIBLE_FATAL_INVARIANT(target.address() == address && !is_free(address) && is_free(old_address));
    }

    static void linear() {}

    // Empty: a moved-from region holds no address and no bytes.
    static void empty() {
        Owner source = map_one();
        Address const address = source.address();
        {
            Owner target{static_cast<Owner&&>(through(source))};
            CRUCIBLE_FATAL_INVARIANT(target.usable_bytes() == kBytes.raw() && target.data_mut() != nullptr);
            CRUCIBLE_FATAL_INVARIANT(through(source).address() == Address{} && through(source).usable_bytes() == 0);
            CRUCIBLE_FATAL_INVARIANT(through(source).data_mut() == nullptr);
        }
        CRUCIBLE_FATAL_INVARIANT(is_free(address));
    }
};

// ── The shared arena and a share of it ──────────────────────────────────

struct[[= ::foundation::brand::arena_family_brand{}]] SharedProbeTag final {};
using ProbeArena = ::foundation::core::SharedArena<SharedProbeTag>;
using ProbeShare = ::foundation::core::ArenaKept<int const, SharedProbeTag>;

ProbeArena probe_shared_arena() {
    return ::foundation::core::mint_shared_arena<SharedProbeTag>(
        kAlloc, ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{std::size_t{256}});
}

// The writer of a shared arena counts the shares, so the count shows each release.  An object of
// the arena holds no owner, so there is no child move and no linear element.
struct SharedArenaProbe {
    using Owner = ProbeArena;

    // A lost share is a leak, and a share that ends two times ends the arena below the object.
    static void self_move() {
        Owner held = probe_shared_arena();
        ProbeShare const kept = held.make<int const>(kAlloc, 1);
        {
            Owner inner{static_cast<Owner&&>(held)};
            move_into(inner, inner);
        }
        CRUCIBLE_FATAL_INVARIANT(*kept.ref() == 1);
    }

    static void child_move() {}

    // The assignment gives the share of the old arena back, and a share of an object keeps that
    // arena.
    static void moved_from() {
        Owner target = probe_shared_arena();
        ProbeShare const old = target.make<int const>(kAlloc, 1);
        Owner source = probe_shared_arena();
        ProbeShare const other = source.make<int const>(kAlloc, 2);
        target = static_cast<Owner&&>(source);
        CRUCIBLE_FATAL_INVARIANT(target.shares() == 2 && *old.ref() == 1 && *other.ref() == 2);
    }

    static void linear() {}

    // Empty: each door of a moved-from writer ends the process.
    static void empty() {
        ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
        Owner source = probe_shared_arena();
        Owner const target{static_cast<Owner&&>(through(source))};
        CRUCIBLE_FATAL_INVARIANT(target.shares() == 1);
        expect_dies(
            test, [&source] noexcept { static_cast<void>(through(source).shares()); },
            ::foundation::core::TextView{
                "foundation: fatal: a SharedArena that holds no arena: the program moved it before"});
    }
};

struct ArenaKeptProbe {
    using Owner = ProbeShare;

    static void self_move() {
        ProbeArena arena = probe_shared_arena();
        {
            Owner held = arena.make<int const>(kAlloc, 1);
            move_into(held, held);
            CRUCIBLE_FATAL_INVARIANT(arena.shares() == 2);
        }
        CRUCIBLE_FATAL_INVARIANT(arena.shares() == 1);
    }

    static void child_move() {}

    // The assignment gives the old share back, and the source ends with none.
    static void moved_from() {
        ProbeArena arena = probe_shared_arena();
        {
            Owner target = arena.make<int const>(kAlloc, 1);
            Owner source = arena.make<int const>(kAlloc, 2);
            target = static_cast<Owner&&>(source);
            CRUCIBLE_FATAL_INVARIANT(arena.shares() == 2 && *target.ref() == 2);
        }
        CRUCIBLE_FATAL_INVARIANT(arena.shares() == 1);
    }

    static void linear() {}

    // Empty: each door of a moved-from share ends the process.
    static void empty() {
        ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
        ProbeArena arena = probe_shared_arena();
        Owner source = arena.make<int const>(kAlloc, 1);
        Owner const target{static_cast<Owner&&>(through(source))};
        CRUCIBLE_FATAL_INVARIANT(*target.ref() == 1);
        expect_dies(
            test, [&source] noexcept { static_cast<void>(through(source).another()); },
            ::foundation::core::TextView{
                "foundation: fatal: an ArenaKept that holds no object: the program moved it before"});
    }
};

// ── The owned thread ────────────────────────────────────────────────────

// The context that starts the threads of the probe: it owns Bg, which starts
// threads, and Alloc for the frame of the thread.
using ThreadStarterCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Bg,
    ::foundation::effects::Row<::foundation::effects::Effect::Bg, ::foundation::effects::Effect::Alloc>>;

// An owned thread whose body does nothing.
::fixy::thread::OwnedThread start_idle_thread() {
    return ::fixy::thread::mint_owned_thread(ThreadStarterCtx{::foundation::effects::testing::bg()},
                                             ::fixy::thread::ThreadOptions{}, [] noexcept {})
        .expect("the thread door starts a thread with the default options");
}

// An owned thread has no element, so it has no child move and no linear
// hazard.  Its move assignment is deleted, because an assignment over a live
// owner would join its thread at a line that shows no join, so it has no
// self-move.  test/fixy/test_os_owned_thread.cpp runs its joins.
struct OwnedThreadProbe {
    using Owner = ::fixy::thread::OwnedThread;

    static void self_move() { static_assert(!MoveAssignable<Owner>); }

    static void child_move() {}

    // Moved-from: the target takes the thread and joins it.
    static void moved_from() {
        Owner source = start_idle_thread();
        Owner taken{static_cast<Owner&&>(source)};
        CRUCIBLE_FATAL_INVARIANT(taken.holds_thread());
        static_cast<Owner&&>(taken).join();
    }

    static void linear() {}

    // Empty: a moved-from owner holds no thread, and its join ends the
    // process.
    static void empty() {
        ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
        Owner source = start_idle_thread();
        Owner target{static_cast<Owner&&>(through(source))};
        CRUCIBLE_FATAL_INVARIANT(target.holds_thread());
        CRUCIBLE_FATAL_INVARIANT(!through(source).holds_thread());
        // The target joins first, so the child of the death test starts from a
        // process with no other thread.
        static_cast<Owner&&>(target).join();
        expect_dies(
            test, [&source] noexcept { static_cast<Owner&&>(through(source)).join(); },
            ::foundation::core::TextView{
                "foundation: fatal: a join of an OwnedThread that holds no thread: a move or a join emptied it"});
    }
};

// ── The owned region ────────────────────────────────────────────────────

// The tag of the permission of the probe regions.
struct ProbeRegionTag final {
    using permission_row = ::foundation::effects::Row<>;
};

// The arena of the probe regions.
struct[[= ::foundation::brand::arena_family_brand{}]] ProbeRegionFamily final {};
[[nodiscard]] ::foundation::core::BumpArena<ProbeRegionFamily> probe_region_arena() noexcept {
    return ::foundation::core::mint_bump_arena<ProbeRegionFamily>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{std::size_t{1} << 12});
}

// A region owns no storage: its arena does.  So it has no child move, and
// its elements are implicit-lifetime words, so it has no linear element.  It
// holds a linear permission, so its move assignment is deleted, as for an
// owned thread, and it has no self-move.  test/fixy/test_owned_region.cpp
// runs its split and its recombine.  The roster reads the region of a brand
// of the probe.  Each hazard makes a region of the brand of the root
// permission of its own call site, which stays in the hazard.
struct OwnedRegionProbe {
    struct RosterBrand final {};
    using Owner = ::fixy::OwnedRegion<std::uint64_t, ProbeRegionTag, RosterBrand>;

    static void self_move() { static_assert(!MoveAssignable<Owner>); }

    static void child_move() {}

    // Moved-from: the target takes the run and the permission.
    static void moved_from() {
        auto arena = probe_region_arena();
        auto source =
            ::fixy::mint_owned_region<std::uint64_t>(kAlloc, arena, ::foundation::core::ElementCount{4},
                                                     ::foundation::permissions::mint_permission_root<ProbeRegionTag>());
        using Region = decltype(source);
        static_assert(!MoveAssignable<Region>);
        Region taken{static_cast<Region&&>(source)};
        CRUCIBLE_FATAL_INVARIANT(taken.size() == 4);
        ::foundation::linear::drop(std::move(taken).release());
    }

    static void linear() {}

    // Empty: a moved-from region covers no element, and its borrow is empty.
    // The end consumes the permission of the moved-from region too, which a
    // move took.
    static void empty() {
        auto arena = probe_region_arena();
        auto source =
            ::fixy::mint_owned_region<std::uint64_t>(kAlloc, arena, ::foundation::core::ElementCount{4},
                                                     ::foundation::permissions::mint_permission_root<ProbeRegionTag>());
        using Region = decltype(source);
        Region target{static_cast<Region&&>(through(source))};
        CRUCIBLE_FATAL_INVARIANT(target.size() == 4);
        CRUCIBLE_FATAL_INVARIANT(through(source).size() == 0 && through(source).empty());
        CRUCIBLE_FATAL_INVARIANT(::fixy::mint_borrowed(through(source)).size() == 0);
        ::foundation::linear::drop(std::move(target).release());
        ::foundation::linear::drop(std::move(source).release());
    }
};

// Runs each hazard of one probe.  Each hazard ends with no live node.
template <class Probe>
void run_probe() {
    Probe::self_move();
    Probe::moved_from();
    Probe::child_move();
    Probe::linear();
    Probe::empty();
    CRUCIBLE_FATAL_INVARIANT(live_nodes == 0);
}

// ── The roster ──────────────────────────────────────────────────────────

// The probes, and the gaps of their owners against the roster of the core.
// The check file of foundation/core/Owner.h proves with a stand-in roster
// that the count can go above zero.
template <class... Probes>
struct ProbeList {
    using Homes = ::foundation::core::OwnerHomes<::foundation::core::owner_state_home, ::fixy::owner_state_home>;
    static constexpr auto gaps = ::foundation::core::count_owner_roster_gaps<Homes, typename Probes::Owner...>();

    static void run() { (run_probe<Probes>(), ...); }
};

using AllProbes = ProbeList<BoxProbe, HoleProbe, HeapArrayProbe, MaskedArrayProbe, GrowTextProbe, HeapTextProbe,
                            SegmentListProbe, SmallListProbe, AlignedBytesProbe, AnyAlignedBytesProbe, HeapBitSetProbe,
                            SlotMapProbe, SwissTableBufferProbe, OwnedMmapProbe, GuardedRegionProbe, SharedArenaProbe,
                            ArenaKeptProbe, OwnedThreadProbe, OwnedRegionProbe>;

static_assert(AllProbes::gaps == 0,
              "an owner state of the core has no probe in this file, or a probe names an owner off the core, an owner "
              "with a move of its own, or the state of another probe");

}  // namespace

int main() {
    AllProbes::run();
    return 0;
}
