// The compile-time checks of foundation/core/ArenaShare.h.

#include <foundation/core/ArenaShare.h>

#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::arena_share_checks {

namespace tr = ::foundation::transfer;

struct[[= ::foundation::brand::arena_family_brand{}]] KernelTag final {};
struct[[= ::foundation::brand::arena_family_brand{}]] OtherTag final {};
struct[[= ::foundation::brand::arena_family_brand{}]] Home final {};

struct Plain final {
    std::uint64_t word = 0;
};
struct Counted final {
    mutable std::uint64_t reads = 0;
};
struct[[= tr::thread_bound{}]] Bound final {
    std::uint64_t word = 0;
};

using Kept = ArenaKept<Plain const, KernelTag>;
using Counter = Atomic<std::uint64_t>;
using KeptCounter = ArenaKept<Counter, KernelTag>;
using Slot = KeptSlot<Plain const, KernelTag>;

// An object with some owners is const and two threads can read it, or two threads can write it.
static_assert(KeptObject<Plain const> && KeptObject<int const> && KeptObject<Counter> && KeptObject<Counter const>);
static_assert(!KeptObject<Plain> && !KeptObject<Counted const> && !KeptObject<Counted>);
static_assert(!KeptObject<Bound> && !KeptObject<Plain const&> && !KeptObject<void const>);

// ── The share ─────────────────────────────────────────────────────────

// The base of a cell takes no bytes, also below an object with a seal.  So a word of the base has
// the address of the object.
static_assert(sizeof(KeptCell<Plain>) == sizeof(Plain) + sizeof(void*));
static_assert(sizeof(KeptCell<Counter>) == sizeof(Counter) + sizeof(void*));
static_assert(!std::is_trivially_copyable_v<KeptBase> && !std::is_copy_assignable_v<KeptCell<Plain>>);

// A share is one word.  It moves, and it does not copy.
static_assert(sizeof(Kept) == sizeof(void*) && alignof(Kept) == alignof(void*));
static_assert(std::is_nothrow_move_constructible_v<Kept> && std::is_nothrow_move_assignable_v<Kept>);
static_assert(!std::is_copy_constructible_v<Kept> && !std::is_copy_assignable_v<Kept>);
static_assert(!std::is_default_constructible_v<Kept>, "only a shared arena makes a share");

// A Ref is no share, and the tag and the const of the object are parts of the type.
static_assert(!std::is_constructible_v<Kept, Ref<Plain const, KernelTag>>);
static_assert(!std::is_constructible_v<Kept, ArenaKept<Plain const, OtherTag>&&>);
static_assert(!std::is_constructible_v<ArenaKept<Counter const, KernelTag>, KeptCounter&&>);

// A temporary lends no Ref.
template <class Holder>
concept LendsARef = requires { std::declval<Holder>().ref(); };
static_assert(LendsARef<Kept const&> && LendsARef<Kept&> && !LendsARef<Kept&&> && !LendsARef<Kept const&&>);
static_assert(std::is_same_v<decltype(std::declval<Kept const&>().ref()), Ref<Plain const, KernelTag>>);
static_assert(std::is_same_v<decltype(std::declval<KeptCounter const&>().ref()), Ref<Counter, KernelTag>>);
static_assert(std::is_same_v<decltype(std::declval<Kept const&>().another()), Kept>);

// A share is an owner, so it moves to a thread that outlives its sender when its object does.
static_assert(tr::SendableOwned<Kept> && tr::SendableOwned<KeptCounter> && tr::SendableOwned<Option<Kept>>);
static_assert(!tr::Sendable<ArenaKept<Bound const, KernelTag>>);
static_assert(!tr::SendableOwned<ArenaKept<Ref<int const, OtherTag> const, KernelTag>>);

// ── The slot ──────────────────────────────────────────────────────────

// A slot is one word with no end, so an arena can hold it.  No code copies it, moves it or
// builds it from bytes.
static_assert(sizeof(Slot) == sizeof(void*) && alignof(Slot) == alignof(void*));
static_assert(std::is_trivially_destructible_v<Slot> && !std::is_trivially_copyable_v<Slot>);
static_assert(!std::is_copy_constructible_v<Slot> && !std::is_move_constructible_v<Slot>);
static_assert(!std::is_default_constructible_v<Slot>);

// The holder of a slot is a class that only an arena of the named tag builds.
struct Node final {
    explicit Node(ArenaBuildKey<Home, Node> /*key*/) noexcept : slot{kept_slot_key<Node, Home>{}, *this} {}
    Slot slot;
};
struct Open final {
    int value = 0;
};
struct NoSlot final {
    explicit NoSlot(ArenaBuildKey<Home, NoSlot> /*key*/) noexcept {}
    NoSlot(NoSlot const&) = delete("only an arena builds one");
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};
static_assert(SlotHolder<Node, Home> && !SlotHolder<Node, OtherTag> && !SlotHolder<Open, Home>);
static_assert(is_built_only_by_arena_v<NoSlot, Home> && !SlotHolder<NoSlot, Home>, "the holder has a slot");
static_assert(std::is_constructible_v<Slot, kept_slot_key<Node, Home> const&, Node const&>);
static_assert(!std::is_constructible_v<Slot, Node const&>, "the holder alone is no proof of the place");
static_assert(!std::is_constructible_v<Slot, kept_slot_key<Open, Home> const&, Open const&>);
static_assert(!std::is_constructible_v<Slot, kept_slot_key<NoSlot, Home> const&, NoSlot const&>);
static_assert(!std::is_constructible_v<Slot, kept_slot_key<Node, OtherTag> const&, Node const&>);
static_assert(!std::is_default_constructible_v<kept_slot_key<Node, Home>>);
static_assert(!std::is_copy_constructible_v<kept_slot_key<Node, Home>>);

// Two threads can use one slot, because each owner of a share can use its object.
static_assert(tr::Shareable<Slot> && tr::Synchronized<Slot> && tr::Shareable<Node>);
static_assert(tr::Shareable<KeptSlot<Counter, KernelTag>> && tr::Synchronized<KeptSlot<Counter, KernelTag>>);

// The walk finds a slot in the class, in a base, in a member and in an array of one.
struct SlotBase {
    Slot slot;
};
struct Derived final : SlotBase {};
struct HoldsNode final {
    Node node;
};
struct HoldsRef final {
    Ref<Node const, Home> node;
};
struct HoldsReference final {
    Node const& node;
};
struct HoldsFour final : SlotBase {
    Node const node;
    FixedArray<HoldsNode, 2> nodes;
};
static_assert(HoldsKeptSlot<Slot> && HoldsKeptSlot<Node> && HoldsKeptSlot<HoldsNode> && HoldsKeptSlot<Derived>);
static_assert(HoldsKeptSlot<Slot[2]> && HoldsKeptSlot<FixedArray<HoldsNode, 2>>);
static_assert(kept_slot_count_v<Slot> == 1 && kept_slot_count_v<Derived> == 1 && kept_slot_count_v<HoldsFour> == 4);
static_assert(kept_slot_count_v<Node const[2][3]> == 6);
static_assert(!HoldsKeptSlot<Plain> && !HoldsKeptSlot<int> && !HoldsKeptSlot<Kept>);
static_assert(!HoldsKeptSlot<HoldsRef> && !HoldsKeptSlot<HoldsReference>, "a name of a node holds no slot of it");

}  // namespace detail::arena_share_checks

}  // namespace foundation::core
