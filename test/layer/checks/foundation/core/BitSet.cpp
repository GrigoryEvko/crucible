// The compile-time checks of foundation/core/BitSet.h.

#include <foundation/core/BitSet.h>

#include <foundation/Linear.h>
#include <foundation/core/Verbs.h>
#include <foundation/reflect/Annotation.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::bit_set_checks {

struct SlotTag final {};
struct OpTag final {};

// Two roles of an Index: the slots of an op and the arguments of a schema.
struct SlotRole final {};
struct ArgumentRole final {};
using SlotKey = Side<SlotRole, Index<5>>;
using ArgumentKey = Side<ArgumentRole, Index<32>>;

// The scalar slots of an op and the argument positions of a schema: two
// domains of keys.
enum class ScalarSlot : std::uint8_t {
    first,
    second,
    third,
    fourth,
    fifth
};
enum class ArgumentPosition : std::uint8_t {
    receiver,
    other,
    alpha
};
// An enum of a negative enumerator.
enum class Signed : std::int8_t {
    below = -1,
    zero = 0
};
// An unscoped enum.
enum Plain : std::uint8_t {
    plain_first
};

// A fixed set holds its bits in the smallest word that holds N bits, and in
// words of 64 bits past 64 positions.  The seal takes no byte.  A set copies
// and is trivially destructible, and the seal makes it not trivially
// copyable, so std::bit_cast builds no set.  A heap set holds a pointer and
// the count, moves and does not copy, and its state is an owner state of the
// core.
static_assert(sizeof(BitSet<1>) == 1 && sizeof(BitSet<5>) == 1 && sizeof(BitSet<8>) == 1);
static_assert(sizeof(BitSet<15>) == 2 && sizeof(BitSet<16>) == 2 && sizeof(BitSet<17>) == 4);
static_assert(sizeof(BitSet<33>) == 8 && sizeof(BitSet<64>) == 8 && sizeof(BitSet<65>) == 16);
static_assert(sizeof(BitSet<130>) == 3 * sizeof(std::uint64_t) && sizeof(BitSet<5, ScalarSlot>) == 1);
static_assert(std::is_nothrow_copy_constructible_v<BitSet<130>> && std::is_trivially_destructible_v<BitSet<130>>);
static_assert(!std::is_trivially_copyable_v<BitSet<130>> && !std::is_trivially_copyable_v<BitSet<5, ScalarSlot>>);
static_assert(sizeof(HeapBitSet<SlotTag>) == 2 * sizeof(std::size_t));
static_assert(std::is_nothrow_move_constructible_v<HeapBitSet<SlotTag>>
              && std::is_nothrow_move_assignable_v<HeapBitSet<SlotTag>>);
static_assert(!std::is_copy_constructible_v<HeapBitSet<SlotTag>> && !std::is_copy_assignable_v<HeapBitSet<SlotTag>>);
static_assert(OwnerState<owner::HeapBitSetState<Alloc>>);

// The state shows the block that it took also for the words of the largest count of
// ids, whose bits are one more than that count.
template <std::size_t Words>
inline constexpr bool shows_its_words =
    keeps_block_<owner::HeapBitSetState<Alloc>>({.first = nullptr, .count = ElementCount{Words}});
static_assert(word_count_of_(0xFFFFFFFFU) == std::size_t{1} << 26);
static_assert(shows_its_words<1> && shows_its_words<(std::size_t{1} << 26) - 1>
              && shows_its_words<std::size_t{1} << 26>);

// The keys: Index<N> of the same N, a scoped enum whose word holds each
// position below N, and an Id whose word holds each position below N.  An
// unscoped enum, a number, an Index of a different N, an enum of a narrow
// word and an Id of a narrow word are no keys.  The gate reads no enumerator:
// the class of the set refuses an enumerator at or past N, also one below
// zero (the fixture neg_core_bit_set_enumerator_past_count).
static_assert(BitSetKey<Index<64>, 64> && !BitSetKey<Index<65>, 64> && !BitSetKey<Index<63>, 64>);
static_assert(BitSetKey<ScalarSlot, 5> && BitSetKey<ScalarSlot, 256> && !BitSetKey<ScalarSlot, 257>);
static_assert(!BitSetKey<Plain, 4> && !BitSetKey<std::size_t, 64> && !BitSetKey<int, 8>);
static_assert(BitSetKey<Id<OpTag, std::uint8_t>, 255> && !BitSetKey<Id<OpTag, std::uint8_t>, 256>);
static_assert(BitSetKey<Id<OpTag, std::uint64_t>, 1000> && BitSetKey<Signed, 4>);
static_assert(enumerators_below_<ScalarSlot>(5) && !enumerators_below_<ScalarSlot>(4));
static_assert(!enumerators_below_<Signed>(4) && enumerators_below_<Index<8>>(8));

// A Side of the Index<N> of the set is a key of a role.  The Index proves its
// bound, and the tag keeps the keys of two roles apart.  A Side of an Index of
// a different N, or of a number, is no key.
static_assert(BitSetKey<SlotKey, 5> && BitSetKey<ArgumentKey, 32> && !BitSetKey<SlotKey, 6>);
static_assert(!BitSetKey<Side<SlotRole, std::size_t>, 5> && !BitSetKey<Side<SlotRole, Index<4>>, 5>);
static_assert(BitKeyKind<SlotKey>::is_proven && sizeof(BitSet<5, SlotKey>) == 1);

// An indexed key: a final class of a domain that holds an Index of the count
// of the set, gives it through index(), and makes itself from one only by an
// explicit construction.  The Index proves its bound.  A class whose Index
// converts to it, a class that is not final, and a class of an Index of
// another count are no keys.
class LaneKey final {
public:
    using index_type = Index<5>;
    constexpr explicit LaneKey(index_type index) noexcept : index_{index} {}
    [[nodiscard]] constexpr index_type index() const noexcept { return index_; }

private:
    index_type index_;
};
class ConvertedLaneKey final {
public:
    using index_type = Index<5>;
    constexpr ConvertedLaneKey(index_type index) noexcept : index_{index} {}
    [[nodiscard]] constexpr index_type index() const noexcept { return index_; }

private:
    index_type index_;
};
class OpenLaneKey {
public:
    using index_type = Index<5>;
    constexpr explicit OpenLaneKey(index_type index) noexcept : index_{index} {}
    [[nodiscard]] constexpr index_type index() const noexcept { return index_; }

private:
    index_type index_;
};
static_assert(BitSetKey<LaneKey, 5> && !BitSetKey<LaneKey, 6> && !BitSetKey<LaneKey, 4>);
static_assert(!BitSetKey<ConvertedLaneKey, 5> && !BitSetKey<OpenLaneKey, 5>);
static_assert(BitKeyKind<LaneKey>::is_proven && sizeof(BitSet<5, LaneKey>) == 1);

// The walk of a set of indexed keys gives each key of the set in the order
// of its Index.
[[nodiscard]] consteval bool walks_indexed_keys() {
    BitSet<5, LaneKey> lanes{};
    lanes.set(LaneKey{Index<5>{StaticIndex<4>{}}});
    lanes.set(LaneKey{Index<5>{StaticIndex<1>{}}});
    std::size_t const order = lanes.with_keys([](auto const& keys) {
        std::size_t positions = 0;
        for (LaneKey const lane : keys)
            positions = positions * 10 + lane.index().raw();
        return positions;
    });
    return order == 14 && lanes.test(LaneKey{Index<5>{StaticIndex<4>{}}})
        && !lanes.test(LaneKey{Index<5>{StaticIndex<0>{}}});
}
static_assert(walks_indexed_keys());

// A fixed set takes its key, an Index of a smaller count, and no number.  An
// index of a larger set and a key of a different domain do not convert.
template <class Set, class Key>
concept Tests = requires(Set const& set, Key key) { set.test(key); };
template <class Set, class Key>
concept Sets = requires(Set& set, Key key) { set.set(key); };
static_assert(Tests<BitSet<64>, Index<64>> && Tests<BitSet<64>, Index<8>> && Tests<BitSet<64>, StaticIndex<63>>);
static_assert(!Tests<BitSet<64>, Index<65>> && !Tests<BitSet<64>, std::size_t> && !Tests<BitSet<64>, int>);
static_assert(!Tests<BitSet<64>, StaticIndex<64>> && !Sets<BitSet<64>, Index<128>>
              && !Sets<BitSet<64> const, Index<64>>);
static_assert(Tests<BitSet<5, ScalarSlot>, ScalarSlot> && !Tests<BitSet<5, ScalarSlot>, ArgumentPosition>);
static_assert(!Tests<BitSet<5, ScalarSlot>, Index<5>> && !Tests<BitSet<5>, ScalarSlot>);
static_assert(!Sets<BitSet<5, ScalarSlot>, std::uint8_t>
              && Sets<BitSet<16, Id<OpTag, std::uint8_t>>, Id<OpTag, std::uint8_t>>);
// A set of a role takes the key of its role, and no key of another role, no
// bare Index of either count and no number.  The Index of a smaller count
// converts to the Index of a larger one, and the tag stops that conversion.
static_assert(Tests<BitSet<5, SlotKey>, SlotKey> && Tests<BitSet<32, ArgumentKey>, ArgumentKey>);
static_assert(!Tests<BitSet<32, ArgumentKey>, SlotKey> && !Tests<BitSet<5, SlotKey>, ArgumentKey>);
static_assert(!Tests<BitSet<32, ArgumentKey>, Index<5>> && !Tests<BitSet<32, ArgumentKey>, Index<32>>);
static_assert(!Sets<BitSet<5, SlotKey>, Side<ArgumentRole, Index<5>>> && !Sets<BitSet<5, SlotKey>, std::uint8_t>);

// A heap set takes the id of its own domain, and no id of a different domain
// and no number.
static_assert(Tests<HeapBitSet<SlotTag>, BitId<SlotTag>> && Sets<HeapBitSet<SlotTag>, BitId<SlotTag>>);
static_assert(!Tests<HeapBitSet<SlotTag>, BitId<OpTag>> && !Sets<HeapBitSet<SlotTag>, BitId<OpTag>>);
static_assert(!Tests<HeapBitSet<SlotTag>, std::uint32_t> && !Tests<HeapBitSet<SlotTag>, Id<SlotTag, std::uint64_t>>);

// The operations of two sets take a set of the same type.
template <class Set, class Other>
concept Unites = requires(Set& set, Other const& other) { set.unite(other); };
static_assert(Unites<BitSet<64>, BitSet<64>> && !Unites<BitSet<64>, BitSet<65>>);
static_assert(!Unites<BitSet<5, ScalarSlot>, BitSet<5>> && Unites<BitSet<5, ScalarSlot>, BitSet<5, ScalarSlot>>);
static_assert(Unites<HeapBitSet<SlotTag>, HeapBitSet<SlotTag>> && !Unites<HeapBitSet<SlotTag>, HeapBitSet<OpTag>>);

// No set gives a cursor to a caller: a set has no begin() and no end(), and
// with_keys lends the walk of its keys to a body.  The walk and its cursors do
// not copy and do not move, so no cursor outlives the call of the door.  A walk
// of a temporary set is refused.
template <class Set>
concept WalksTemporary = requires { std::declval<Set>().begin(); };
template <class Set>
concept GivesCursor = requires(Set const& set) { set.begin(); };
static_assert(!WalksTemporary<BitSet<64>> && !WalksTemporary<HeapBitSet<SlotTag>>);
static_assert(!GivesCursor<BitSet<64>> && !GivesCursor<BitSet<5, ScalarSlot>> && !GivesCursor<HeapBitSet<SlotTag>>);
template <class Walk>
concept StaysInItsFrame = !std::is_copy_constructible_v<Walk> && !std::is_move_constructible_v<Walk>
                       && !std::is_copy_assignable_v<Walk> && !std::is_move_assignable_v<Walk>;
static_assert(StaysInItsFrame<BitKeys<Index<64>, std::uint64_t>> && StaysInItsFrame<BitKeys<SlotKey, std::uint8_t>>);
static_assert(StaysInItsFrame<BitCursor<Index<64>, std::uint64_t>>
              && StaysInItsFrame<BitCursor<BitId<SlotTag>, std::uint64_t>>);
// A body whose result holds a cursor binds to no door.
template <class Set>
concept LendsCursorOut =
    requires(Set const& set) { set.with_keys([](auto const & keys) noexcept { return keys.begin(); }); };
static_assert(!LendsCursorOut<BitSet<64>> && !LendsCursorOut<HeapBitSet<SlotTag>>);
// The door with_keys of each set that takes a body states borrow_match{}, and it
// calls the body through the arm gate call_arm, so a body that reaches a writer
// of the set while the walk reads its words does not compile.  The check counts
// the specializations for a body that reads the keys: the door gives one with
// the mark, and the refusal of a temporary set gives one with no mark.
template <class Keys>
struct ReadsKeys {
    int operator()(Keys const&) const noexcept { return 0; }
};
template <class Set, class Keys>
consteval int marked_walks() {
    int marked = 0;
    auto const count_walk = [&marked](std::meta::info member) {
        if (!::foundation::reflect::has_identifier_named(member, "with_keys")
            || !std::meta::is_function_template(member) || !std::meta::can_substitute(member, {^^ReadsKeys<Keys>})) {
            return false;
        }
        std::meta::info const walk = std::meta::substitute(member, {^^ReadsKeys<Keys>});
        marked += ::foundation::reflect::carries_annotation(walk, ^^::foundation::linear::borrow_match) ? 1 : 0;
        return false;
    };
    static_cast<void>(::foundation::reflect::find_member(^^Set, std::meta::access_context::unprivileged(), count_walk));
    return marked;
}
static_assert(marked_walks<HeapBitSet<SlotTag>, BitKeys<BitId<SlotTag>, std::uint64_t>>() == 1);
static_assert(marked_walks<BitSet<256>, BitKeys<Index<256>, std::uint64_t>>() == 1);
static_assert(marked_walks<BitSet<5, ScalarSlot>, BitKeys<ScalarSlot, std::uint8_t>>() == 1);

// The word of a set of at most 64 positions is its storage word, and a set
// past 64 positions has no word.
template <class Set>
concept HasBits = requires(Set const& set) { set.bits(); };
static_assert(std::is_same_v<decltype(std::declval<BitSet<5> const&>().bits()), std::uint8_t>);
static_assert(std::is_same_v<decltype(std::declval<BitSet<16> const&>().bits()), std::uint16_t>);
static_assert(std::is_same_v<decltype(std::declval<BitSet<64> const&>().bits()), std::uint64_t>);
static_assert(HasBits<BitSet<64>> && !HasBits<BitSet<65>>);

// The constraints of the mints: the word type of the set, the allocation
// capability, and a class that names a domain.
static_assert(CanMintBitSetFromBits<5, Index<5>, std::uint8_t> && CanMintBitSetFromBits<64, Index<64>, std::uint64_t>);
static_assert(CanMintBitSetFromBits<15, ScalarSlot, std::uint16_t>);
static_assert(!CanMintBitSetFromBits<5, Index<5>, std::uint16_t> && !CanMintBitSetFromBits<5, Index<5>, int>);
static_assert(!CanMintBitSetFromBits<65, Index<65>, std::uint64_t>);
struct OtherMarker final {};
static_assert(CanMintHeapBitSet<SlotTag, Alloc> && !CanMintHeapBitSet<SlotTag, OtherMarker>);
static_assert(!CanMintHeapBitSet<int, Alloc>);

// The surface of each set is closed over the shared verbs and the names of
// the family.
inline constexpr TextView bit_set_names{"index_type set reset test bits is_empty clear lowest take_lowest first_run "
                                        "longest_run unite intersect subtract flip is_subset_of is_disjoint_from "
                                        "extent with_keys"};
CRUCIBLE_CLOSED_SURFACE(bit_set_names, BitSet<1>);
CRUCIBLE_CLOSED_SURFACE(bit_set_names, BitSet<130>);
CRUCIBLE_CLOSED_SURFACE(bit_set_names, BitSet<5, ScalarSlot>);
CRUCIBLE_CLOSED_SURFACE(bit_set_names, HeapBitSet<SlotTag>);
CRUCIBLE_CLOSED_SURFACE(bit_set_names, BitCursor<Index<64>, std::uint64_t>, CursorProtocol);
CRUCIBLE_CLOSED_SURFACE(bit_set_names, BitCursor<ScalarSlot, std::uint8_t>, CursorProtocol);
CRUCIBLE_CLOSED_SURFACE(bit_set_names, BitCursor<SlotKey, std::uint8_t>, CursorProtocol);
CRUCIBLE_CLOSED_SURFACE(bit_set_names, BitCursor<BitId<SlotTag>, std::uint64_t>, CursorProtocol);

// The set of the indexes at the positions of a list, with the extent N.
template <std::size_t N, class... Positions>
[[nodiscard]] consteval BitSet<N> set_of(Positions... positions) noexcept {
    BitSet<N> set{};
    (set.set(Index<N>::check(positions).expect("each position is below N")), ...);
    return set;
}

// The sum of the indexes of a walk, each plus one, so an index 0 counts.
template <std::size_t N>
[[nodiscard]] consteval std::size_t walk_sum(BitSet<N> const& set) noexcept {
    return set.with_keys([](auto const& keys) noexcept {
        std::size_t sum = 0;
        for (Index<N> const index : keys) {
            sum += index.raw() + 1;
        }
        return sum;
    });
}

// set, reset, test, size, the walk and clear in a constant evaluation, at
// counts that end inside a word, at a word, and past a word.
[[nodiscard]] consteval bool one_set_verbs() noexcept {
    BitSet<65> set = set_of<65>(0u, 5u, 63u, 64u);
    bool const is_held =
        set.test(index<0>()) && set.test(index<63>()) && set.test(index<64>()) && !set.test(index<1>());
    bool const is_counted = set.size() == 4 && !set.is_empty() && walk_sum(set) == 1 + 6 + 64 + 65;
    set.reset(index<63>());
    set.reset(index<62>());
    bool const is_reset = set.size() == 3 && !set.test(index<63>()) && walk_sum(set) == 1 + 6 + 65;
    set.clear();
    BitSet<1> one{};
    one.set(index<0>());
    BitSet<130> wide = set_of<130>(129u, 128u, 2u);
    BitSet<15> narrow = set_of<15>(14u, 0u, 7u, 8u);
    return is_held && is_counted && is_reset && set.is_empty() && set.size() == 0 && walk_sum(set) == 0
        && one.size() == 1 && walk_sum(one) == 1 && walk_sum(wide) == 3 + 129 + 130 && narrow.size() == 4
        && walk_sum(narrow) == 15 + 1 + 8 + 9 && narrow.bits() == 0x4181u;
}
static_assert(one_set_verbs());

// The four changes and the three queries of two sets.
[[nodiscard]] consteval bool two_set_operations() noexcept {
    BitSet<130> const left = set_of<130>(1u, 64u, 129u);
    BitSet<130> const right = set_of<130>(64u, 100u);
    BitSet<130> united = left;
    united.unite(right);
    BitSet<130> common = left;
    common.intersect(right);
    BitSet<130> rest = left;
    rest.subtract(right);
    BitSet<130> flipped = left;
    flipped.flip(right);
    BitSet<5> small = set_of<5>(0u, 4u);
    small.flip(set_of<5>(4u, 3u));
    return united == set_of<130>(1u, 64u, 100u, 129u) && common == set_of<130>(64u) && rest == set_of<130>(1u, 129u)
        && flipped == set_of<130>(1u, 100u, 129u) && common.is_subset_of(left) && common.is_subset_of(right)
        && !left.is_subset_of(right) && rest.is_disjoint_from(right) && !left.is_disjoint_from(right)
        && BitSet<130>{}.is_subset_of(left) && !(left == right) && small.bits() == 0x09u;
}
static_assert(two_set_operations());

// A set of a domain key: its walk gives the keys, and the word of the set
// goes out and comes back.  A word with a bit past the positions is refused.
[[nodiscard]] consteval bool domain_keys_and_words() noexcept {
    BitSet<5, ScalarSlot> slots{};
    slots.set(ScalarSlot::fifth);
    slots.set(ScalarSlot::second);
    std::size_t walked = 0;
    bool is_in_order = true;
    std::uint8_t last = 0;
    slots.with_keys([&walked, &is_in_order, &last](auto const& keys) noexcept {
        for (ScalarSlot const slot : keys) {
            auto const raw = static_cast<std::uint8_t>(slot);
            is_in_order = is_in_order && (walked == 0 || raw > last);
            last = raw;
            ++walked;
        }
    });
    std::uint8_t const word = slots.bits();
    BitSet<5, ScalarSlot> const back =
        mint_bit_set_from_bits<5, ScalarSlot>(word).expect("a word of the set holds no bit past it");
    bool const is_refused = mint_bit_set_from_bits<5, ScalarSlot>(std::uint8_t{0x20}).is_none()
                         && mint_bit_set_from_bits<5>(std::uint8_t{0x80}).is_none();
    bool const is_full_word =
        mint_bit_set_from_bits<8>(std::uint8_t{0xFF}).expect("each bit is a position").size() == 8;
    BitSet<16, Id<OpTag, std::uint8_t>> ops{};
    ops.set(Id<OpTag, std::uint8_t>{15});
    return walked == 2 && is_in_order && last == 4 && word == 0x12u && back == slots && back.test(ScalarSlot::second)
        && !back.test(ScalarSlot::first) && is_refused && is_full_word && ops.bits() == 0x8000u;
}
static_assert(domain_keys_and_words());

// A set of a role: its walk gives the keys of the role in order, and its word
// goes out and comes back.
[[nodiscard]] consteval bool role_keys_and_words() noexcept {
    BitSet<5, SlotKey> slots{};
    slots.set(SlotKey{index<4>()});
    slots.set(SlotKey{index<1>()});
    std::size_t const sum = slots.with_keys([](auto const& keys) noexcept {
        std::size_t digits = 0;
        for (SlotKey const slot : keys) {
            digits = digits * 10 + slot.value().raw();
        }
        return digits;
    });
    BitSet<5, SlotKey> const back =
        mint_bit_set_from_bits<5, SlotKey>(slots.bits()).expect("a word of the set holds no bit past it");
    return sum == 14 && slots.bits() == 0x12u && back == slots && back.test(SlotKey{index<1>()})
        && !back.test(SlotKey{index<0>()}) && mint_bit_set_from_bits<5, SlotKey>(std::uint8_t{0x20}).is_none();
}
static_assert(role_keys_and_words());

}  // namespace detail::bit_set_checks

}  // namespace foundation::core
