// The compile-time checks of foundation/core/SlotMap.h.

#include <foundation/core/SlotMap.h>

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/core/Verbs.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::slot_map_checks {

struct HandleTag final {};
struct OtherTag final {};

// A linear value: it moves, it does not copy, and the seal makes its
// assignment user-provided, so it is not trivially copyable.
struct[[= ::foundation::linear::linear{}]] LinearToken final {
    int id = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    constexpr explicit LinearToken(int from) noexcept : id{from} {}
    constexpr LinearToken(LinearToken&& other) noexcept : id{other.id} {}
    constexpr LinearToken& operator=(LinearToken&& other) noexcept {
        id = other.id;
        return *this;
    }
    LinearToken(LinearToken const&) = delete;
};

// A value whose move can throw: remove could lose it, so the map refuses it.
struct ThrowingMove final {
    int value = 0;
    ThrowingMove(ThrowingMove&&) noexcept(false) {}
};

// Two brands of maps of one tag, as two calls of the mint give.
struct MapBrand final {};
struct OtherMapBrand final {};
template <class T, class Generation = std::uint32_t>
using HandleMap = SlotMap<T, HandleTag, MapBrand, Generation>;
using HandleKey = SlotKey<HandleTag, MapBrand>;

using HandleWord = SlotWord<HandleTag, MapBrand>;

// A key is two words: the identity of its map and the word of its slot.  An
// Option of a key has the size of the key.  The word of a key is one word,
// and so is an Option of it.  A map holds three pointers, four counts and its
// identity, moves, and does not copy.  Its state is an owner state of the
// core.
static_assert(sizeof(HandleKey) == 2 * sizeof(std::uint64_t) && alignof(HandleKey) == alignof(std::uint64_t));
static_assert(sizeof(Option<HandleKey>) == sizeof(HandleKey));
static_assert(sizeof(HandleWord) == sizeof(std::uint64_t) && sizeof(Option<HandleWord>) == sizeof(std::uint64_t));
static_assert(std::is_same_v<HandleKey::word_type, HandleWord>);
static_assert(sizeof(SlotMapIdentity) == sizeof(std::uint64_t) && std::is_trivially_copyable_v<SlotMapIdentity>);
static_assert(SlotMapIdentity{} == SlotMapIdentity{});

// No map holds the identity of_no_map(), the largest word, which the empty
// value of an Option of a key holds.  A map with no slots holds zero.  Each
// other map holds one word of the identity counter of the process, which
// starts at first_identity_word and takes one more for each mint
// (foundation/core/Atomic.h).  The counter gets to the largest word only
// after 2^64 mints, and no mint tests that limit.
static_assert(!(SlotMapIdentity::of_no_map() == SlotMapIdentity{}));
static_assert(first_identity_word == 1 && first_identity_word < max_of<std::uint64_t>);
static_assert(sizeof(HandleMap<int>) == 3 * sizeof(void*) + 4 * sizeof(std::uint32_t) + sizeof(SlotMapIdentity));

// Only a map builds a key: no word, no number, no pair of words and no
// identity with a word builds one, and a key has no default value.  The seal
// makes a key not trivially copyable, so std::bit_cast builds none from
// bytes.  The ABI still passes a key in registers.  A key compares with ==
// and has no order (the identity of a map).  Its word has an order.
static_assert(!std::is_default_constructible_v<HandleKey>);
static_assert(!std::is_constructible_v<HandleKey, HandleWord> && !std::is_constructible_v<HandleKey, std::uint64_t>);
static_assert(!std::is_constructible_v<HandleKey, std::uint64_t, std::uint64_t>
              && !std::is_constructible_v<HandleKey, SlotMapIdentity, HandleWord>);
static_assert(!std::is_trivially_copyable_v<HandleKey> && TrivialCopyShape<HandleKey>);
template <class Value>
concept ComparesEqual = requires(Value const& left, Value const& right) {
    { left == right } noexcept -> std::same_as<bool>;
};
template <class Value>
concept HasOrder = requires(Value const& left, Value const& right) { left <=> right; };
static_assert(ComparesEqual<HandleKey> && !HasOrder<HandleKey>);
static_assert(ComparesEqual<HandleWord> && HasOrder<HandleWord>);

// A map of a value whose move or end can be code of a caller holds one more word,
// the count of the doors that run that code.  A map of an owner on the core, which
// moves with no code, holds no count.
static_assert(sizeof(HandleMap<LinearToken>) == sizeof(HandleMap<int>) + sizeof(std::uint64_t));
static_assert(sizeof(HandleMap<HeapArray<int>>) == sizeof(HandleMap<int>));
static_assert(std::is_empty_v<SlotMapLends<int>> && !SlotMapLends<int>::is_lent());
static_assert(std::is_nothrow_move_constructible_v<HandleMap<int>>
              && std::is_nothrow_move_assignable_v<HandleMap<int>>);
static_assert(!std::is_copy_constructible_v<HandleMap<int>> && !std::is_copy_assignable_v<HandleMap<int>>);
static_assert(OwnerState<owner::SlotMapState<int, std::uint32_t>>
              && OwnerState<owner::SlotMapState<LinearToken, std::uint8_t>>);

// A map of a linear value is linear and has no move assignment.  A value
// whose move can throw and a word of a generation of 64 bits are refused.
static_assert(::foundation::linear::is_linear_v<HandleMap<LinearToken>>);
static_assert(!::foundation::linear::is_linear_v<HandleMap<int>>);
static_assert(!std::is_move_assignable_v<HandleMap<LinearToken>>);
static_assert(SlotMapElement<LinearToken> && !SlotMapElement<ThrowingMove> && !SlotMapElement<int const>);
static_assert(GenerationWord<std::uint8_t> && GenerationWord<std::uint32_t> && !GenerationWord<std::uint64_t>);
static_assert(!GenerationWord<int> && !GenerationWord<bool>);

// get and remove take the key of their own domain and brand, and no key of a
// different domain, no key of a different map of the same domain, no number
// and no id of a different word.
template <class Map, class Key>
concept Gets = requires(Map& map, Key key) { map.get(key); };
template <class Map, class Key>
concept Removes = requires(Map& map, Key key) { map.remove(key); };
static_assert(Gets<HandleMap<int>, HandleKey> && Removes<HandleMap<int>, HandleKey>);
static_assert(!Gets<HandleMap<int>, SlotKey<OtherTag, MapBrand>>
              && !Removes<HandleMap<int>, SlotKey<OtherTag, MapBrand>>);
static_assert(!Gets<HandleMap<int>, SlotKey<HandleTag, OtherMapBrand>>
              && !Removes<HandleMap<int>, SlotKey<HandleTag, OtherMapBrand>>);
static_assert(!Gets<HandleMap<int>, std::uint64_t> && !Gets<HandleMap<int>, Id<HandleTag, std::uint32_t>>);
static_assert(Gets<HandleMap<int> const, HandleKey> && !Removes<HandleMap<int> const, HandleKey>);

// get and remove take no word of a key.  admit takes the word of the domain
// and the brand of the map, gives an Option of the key, and takes no number,
// no key and no word of a different domain or brand.
template <class Map, class Word>
concept Admits = requires(Map const& map, Word word) {
    { map.admit(word) } noexcept -> std::same_as<Option<typename Map::key_type>>;
};
static_assert(!Gets<HandleMap<int>, HandleWord> && !Removes<HandleMap<int>, HandleWord>);
static_assert(Admits<HandleMap<int>, HandleWord> && !Admits<HandleMap<int>, std::uint64_t>);
static_assert(!Admits<HandleMap<int>, HandleKey> && !Admits<HandleMap<int>, SlotWord<OtherTag, MapBrand>>);
static_assert(!Admits<HandleMap<int>, SlotWord<HandleTag, OtherMapBrand>>);

// A read, an insert and a walk of a temporary map are refused.
template <class Map>
concept GetsFromTemporary = requires(HandleKey key) { std::declval<Map>().get(key); };
template <class Map>
concept InsertsIntoTemporary = requires { std::declval<Map>().insert(1); };
template <class Map>
concept WalksTemporary = requires { std::declval<Map>().begin(); };
template <class Map>
concept WalksKeysOfTemporary = requires { std::declval<Map>().keys(); };
template <class Map>
concept AdmitsIntoTemporary = requires(HandleWord word) { std::declval<Map>().admit(word); };
static_assert(!AdmitsIntoTemporary<HandleMap<int>> && !AdmitsIntoTemporary<HandleMap<int> const>);
static_assert(!GetsFromTemporary<HandleMap<int>> && !GetsFromTemporary<HandleMap<int> const>);
static_assert(!InsertsIntoTemporary<HandleMap<int>> && !WalksTemporary<HandleMap<int>>);
static_assert(!WalksKeysOfTemporary<HandleMap<int>> && !WalksKeysOfTemporary<HandleMap<int> const>);

// The constraint of the mint: a value, a class that names a domain, a word of
// a generation and the allocation capability.
struct OtherMarker final {};
static_assert(CanMintSlotMap<int, HandleTag, std::uint32_t, Alloc>
              && !CanMintSlotMap<int, HandleTag, std::uint32_t, OtherMarker>);
static_assert(!CanMintSlotMap<int, HandleTag, std::uint64_t, Alloc>
              && !CanMintSlotMap<ThrowingMove, HandleTag, std::uint8_t, Alloc>);

// The constraint of the mint of the map of a member: the arguments of
// mint_slot_map and a member tag, which is the brand of the map.  A brand
// with no mark and a family tag are refused.  The map and its key take the
// tag.  The plant plant-arena-brands of the rule brand-escape shows that the
// rule reads the member tag of a class whose brand is not its first type
// argument, as the brand of a SlotMap is.
struct MapHolder {
    struct[[= ::foundation::brand::arena_member_brand{}]] MapTag final {};
    SlotMap<int, HandleTag, MapTag> map{};
};
struct[[= ::foundation::brand::arena_family_brand{}]] FamilyTag final {};
static_assert(CanMintMemberSlotMap<int, HandleTag, MapHolder::MapTag, std::uint32_t, Alloc>);
static_assert(!CanMintMemberSlotMap<int, HandleTag, MapBrand, std::uint32_t, Alloc>
              && !CanMintMemberSlotMap<int, HandleTag, FamilyTag, std::uint32_t, Alloc>);
static_assert(!CanMintMemberSlotMap<int, HandleTag, MapHolder::MapTag, std::uint32_t, OtherMarker>
              && !CanMintMemberSlotMap<int, HandleTag, MapHolder::MapTag, std::uint64_t, Alloc>);
using MemberMap = decltype(mint_member_slot_map<int, HandleTag, MapHolder::MapTag>(
    std::declval<Alloc>(), std::declval<Quantity<unit::Element, std::uint32_t>>()));
static_assert(std::is_same_v<MemberMap, SlotMap<int, HandleTag, MapHolder::MapTag>>);
static_assert(std::is_same_v<MemberMap::key_type, SlotKey<HandleTag, MapHolder::MapTag>>);

// Each call site of the mint gives a brand of its own, so two maps of one tag
// have two types, and a key of one does not compile against the other.  The
// brands stay in the scope of the function.
consteval bool are_brands_of_two_mints_apart() {
    using FirstMap = decltype(mint_slot_map<int, HandleTag>(std::declval<Alloc>(),
                                                            std::declval<Quantity<unit::Element, std::uint32_t>>()));
    using SecondMap = decltype(mint_slot_map<int, HandleTag>(std::declval<Alloc>(),
                                                             std::declval<Quantity<unit::Element, std::uint32_t>>()));
    return !std::is_same_v<FirstMap, SecondMap> && Gets<FirstMap, typename FirstMap::key_type>
        && !Gets<SecondMap, typename FirstMap::key_type>;
}
static_assert(are_brands_of_two_mints_apart());

// The surface of the map and its walk is closed over the shared verbs and
// the names of the family.
inline constexpr TextView slot_map_names{"element_type key_type insert remove is_empty expect_empty capacity keys "
                                         "admit word_type word"};
CRUCIBLE_CLOSED_SURFACE(slot_map_names, HandleMap<int>);
CRUCIBLE_CLOSED_SURFACE(slot_map_names, HandleKey);
CRUCIBLE_CLOSED_SURFACE(slot_map_names, HandleMap<LinearToken, std::uint8_t>);
CRUCIBLE_CLOSED_SURFACE(slot_map_names, SlotWalk<int const, std::uint32_t, HandleKey>);
CRUCIBLE_CLOSED_SURFACE(slot_map_names, SlotCursor<int, std::uint32_t, int&>, CursorProtocol);
CRUCIBLE_CLOSED_SURFACE(slot_map_names, SlotCursor<int const, std::uint32_t, HandleKey>, CursorProtocol);

// A value of a line of the cache, whose map takes its storage from the
// allocator of an alignment past 16.
struct alignas(64) Line final {
    std::uint64_t first = 0;
};

// The parts of a key, and the layout of the three runs of a map.  The
// generations of a map of bytes start after the values and the stack, and the
// bytes round up to the alignment of the allocation.
static_assert(slot_index_of_(0x0000000500000003ull) == 3 && slot_generation_of_(0x0000000500000003ull) == 5);

// A map holds the generation of each slot as its word, and a SlotGeneration
// is its word.
static_assert(sizeof(SlotGeneration<std::uint8_t>) == 1 && sizeof(SlotGeneration<std::uint32_t>) == 4);
static_assert(std::same_as<decltype(owner::SlotMapState<int, std::uint8_t>{}.generations), std::uint8_t*>);

// The generation of a key is a fact of a type: the constructor of a key of a
// slot takes a LiveGeneration, and it is private.  The word of the empty
// value of an Option of a key has the largest word as its generation, which
// the check door of a live generation refuses for each word of a generation,
// and the largest index, which no key has.  So no key of a slot is the empty
// value, and no door reads the empty value as a key of a slot.
static_assert(!std::is_constructible_v<HandleKey, SlotMapIdentity, std::uint32_t, LiveGeneration<std::uint32_t>>
              && !std::is_constructible_v<HandleKey, SlotMapIdentity, std::uint32_t, LiveGeneration<std::uint8_t>>
              && !std::is_constructible_v<HandleKey, SlotMapIdentity, std::uint32_t, std::uint32_t>);
static_assert(slot_generation_of_(empty_slot_word_) == max_of<std::uint32_t>);
static_assert(LiveGeneration<std::uint32_t>::check(slot_generation_of_(empty_slot_word_)).is_none()
              && LiveGeneration<std::uint16_t>::check(slot_generation_of_(empty_slot_word_)).is_none()
              && LiveGeneration<std::uint8_t>::check(slot_generation_of_(empty_slot_word_)).is_none());
static_assert(slot_index_of_(empty_slot_word_) == max_of<std::uint32_t>);
static_assert(slot_map_layout_<std::uint8_t, std::uint8_t>(3).stack_offset == 4);
static_assert(slot_map_layout_<std::uint8_t, std::uint8_t>(3).generation_offset == 4 + 12);
static_assert(slot_map_layout_<std::uint8_t, std::uint8_t>(3).bytes == 20);
static_assert(slot_map_layout_<std::uint64_t, std::uint32_t>(2).bytes == 16 + 8 + 8);
static_assert(slot_map_layout_<Line, std::uint32_t>(3).generation_offset == 192 + 12);
static_assert(slot_map_layout_<Line, std::uint32_t>(3).bytes == 256);
static_assert(slot_map_alignment_<std::uint8_t> == 4 && slot_map_alignment_<std::uint64_t> == 8);
static_assert(slot_map_alignment_<Line> == 64);

}  // namespace detail::slot_map_checks

}  // namespace foundation::core
