// The compile-time checks of foundation/core/SlotMap.h.

#include <foundation/core/SlotMap.h>

#include <foundation/ByteSeal.h>
#include <foundation/IdBatch.h>
#include <foundation/Linear.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Region.h>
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
// other map holds one word of the identities of the process, which start at
// kFirstDomainId (foundation/IdBatch.h).  Their counter gets to the largest word
// only after 2^54 batches, and no mint tests that limit.
static_assert(!(SlotMapIdentity::of_no_map() == SlotMapIdentity{}));
static_assert(0 < kFirstDomainId && kFirstDomainId < max_of<std::uint64_t>);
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
static_assert(OwnerState<owner::SlotMapState<int, std::uint32_t, Alloc>>
              && OwnerState<owner::SlotMapState<LinearToken, std::uint8_t, Alloc>>);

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
concept WalksTemporary = requires { std::declval<Map>().for_each_value([](int const&) noexcept {}); };
template <class Map>
concept WalksKeysOfTemporary = requires { std::declval<Map>().for_each_key([](HandleKey) noexcept {}); };
template <class Map>
concept AdmitsIntoTemporary = requires(HandleWord word) { std::declval<Map>().admit(word); };
static_assert(!AdmitsIntoTemporary<HandleMap<int>> && !AdmitsIntoTemporary<HandleMap<int> const>);
static_assert(!GetsFromTemporary<HandleMap<int>> && !GetsFromTemporary<HandleMap<int> const>);
static_assert(!InsertsIntoTemporary<HandleMap<int>> && !WalksTemporary<HandleMap<int>>);
static_assert(!WalksTemporary<HandleMap<int> const>);
static_assert(!WalksKeysOfTemporary<HandleMap<int>> && !WalksKeysOfTemporary<HandleMap<int> const>);

// A walk is a body door, and no door gives a cursor or a walk out of a call
// (the walks).  So the map gives no begin(), no end() and no keys().
template <class Map>
concept GivesCursor = requires(Map& map) { map.begin(); } || requires(Map const& map) { map.begin(); }
                   || requires(Map const& map) { map.keys(); };
static_assert(!GivesCursor<HandleMap<int>> && !GivesCursor<HandleMap<LinearToken, std::uint8_t>>);

// The gate of a walk reads the types that a body reaches.  A key, a count and
// a map of a different value type or word reach no map of the walk.  A map, a
// reference to it, and an object that holds one do.  So does a map of the
// same value type and word of a different domain: the state names no tag and
// no brand, and the gate refuses more than it must.
using OtherDomainMap = SlotMap<int, OtherTag, OtherMapBrand>;
struct HoldsMap final {
    HandleMap<int> map{};
};
static_assert(ReachesNoSlotMapOf<HandleKey, int, std::uint32_t>
              && ReachesNoSlotMapOf<std::size_t&, int, std::uint32_t>);
static_assert(ReachesNoSlotMapOf<HandleMap<long>&, int, std::uint32_t>
              && ReachesNoSlotMapOf<HandleMap<int, std::uint8_t>&, int, std::uint32_t>);
static_assert(!ReachesNoSlotMapOf<HandleMap<int>, int, std::uint32_t>
              && !ReachesNoSlotMapOf<HandleMap<int> const&, int, std::uint32_t>);
static_assert(!ReachesNoSlotMapOf<HoldsMap&, int, std::uint32_t>
              && !ReachesNoSlotMapOf<Option<HoldsMap>, int, std::uint32_t>);
static_assert(!ReachesNoSlotMapOf<OtherDomainMap&, int, std::uint32_t>);

// A body of a walk with each gate, and bodies that fail one gate each.  A
// class with a call operator stands for a closure: the gate reads its
// members as the captures of a closure.
struct CountsKeys final {
    std::size_t& count;
    void operator()(HandleKey /*key*/) const noexcept { ++count; }
};
struct ReachesTheMap final {
    HandleMap<int>& map;
    void operator()(HandleKey /*key*/) const noexcept {}
};
struct ReachesAHolder final {
    HoldsMap& holder;
    void operator()(HandleKey /*key*/) const noexcept {}
};
struct HoldsALinearValue final {
    LinearToken token;
    void operator()(HandleKey /*key*/) const noexcept {}
};
struct ReadsValues final {
    std::size_t& count;
    void operator()(int const& /*value*/) const noexcept { ++count; }
};
struct ValueReachesTheMap final {
    HandleMap<int>& map;
    void operator()(int const& /*value*/) const noexcept {}
};
struct ThrowsOnKey final {
    void operator()(HandleKey /*key*/) const {}
};
struct GivesAValue final {
    int operator()(HandleKey /*key*/) const noexcept { return 0; }
};
template <class Map, class Body>
concept WalksKeysWith = requires(Map const& map, Body body) { map.for_each_key(body); };
template <class Map, class Body>
concept WalksValuesWith = requires(Map& map, Body body) { map.for_each_value(body); };
static_assert(SlotKeyBody<CountsKeys, HandleKey> && !SlotKeyBody<ThrowsOnKey, HandleKey>
              && !SlotKeyBody<GivesAValue, HandleKey>);
static_assert(WalksKeysWith<HandleMap<int>, CountsKeys> && !WalksKeysWith<HandleMap<int>, ReachesTheMap>);
static_assert(!WalksKeysWith<HandleMap<int>, ReachesAHolder> && !WalksKeysWith<HandleMap<int>, HoldsALinearValue>);
static_assert(!WalksKeysWith<HandleMap<int>, ThrowsOnKey> && !WalksKeysWith<HandleMap<int>, GivesAValue>);
static_assert(WalksKeysWith<HandleMap<long>, ReachesTheMap> && WalksKeysWith<HandleMap<LinearToken>, CountsKeys>);
static_assert(WalksValuesWith<HandleMap<int>, ReadsValues> && !WalksValuesWith<HandleMap<int>, ValueReachesTheMap>);
static_assert(WalksValuesWith<HandleMap<int> const, ReadsValues>
              && !WalksValuesWith<HandleMap<int> const, ValueReachesTheMap>);

// The constraint of the mint: a value, a class that names a domain, a word of
// a generation and the allocation capability.
struct OtherMarker final {};
// The walk lends no value that can keep a borrow of a local of the body
// (LentElement of foundation/core/CaptureStore.h).  A body that takes such a value
// as const reads it, also on a map that is not const.
struct KeepsNote final {
    View<int const> note{};
};
struct WritesNote final {
    void operator()(KeepsNote& /*value*/) const noexcept {}
};
struct ReadsNote final {
    void operator()(KeepsNote const& /*value*/) const noexcept {}
};
static_assert(WalksValuesWith<HandleMap<KeepsNote>, ReadsNote> && !WalksValuesWith<HandleMap<KeepsNote>, WritesNote>);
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
inline constexpr TextView slot_map_names{"element_type key_type insert insert_with_key remove is_empty expect_empty "
                                         "capacity for_each_value for_each_key admit word_type word place_size "
                                         "place_facts_of no_loss most_block_bytes"};
CRUCIBLE_CLOSED_SURFACE(slot_map_names, HandleMap<int>);
CRUCIBLE_CLOSED_SURFACE(slot_map_names, HandleKey);
CRUCIBLE_CLOSED_SURFACE(slot_map_names, HandleMap<LinearToken, std::uint8_t>);
CRUCIBLE_CLOSED_SURFACE(slot_map_names, SlotWalk<int const, std::uint32_t, int const&>);
CRUCIBLE_CLOSED_SURFACE(slot_map_names, SlotCursor<int, std::uint32_t, int&>, CursorProtocol);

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
static_assert(std::same_as<decltype(SlotMapSlots<int, std::uint8_t>{}.generations), std::uint8_t*>);

// The state adds the facts to the slots, and no byte.
static_assert(sizeof(owner::SlotMapState<int, std::uint8_t, Alloc>) == sizeof(SlotMapSlots<int, std::uint8_t>));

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
template <class T, class Generation>
using StorageOf = typename owner::SlotMapState<T, Generation, Alloc>::facts;
static_assert(StorageOf<std::uint8_t, std::uint8_t>::offset_of<1>(ElementCount{3}) == 4);
static_assert(StorageOf<std::uint8_t, std::uint8_t>::offset_of<2>(ElementCount{3}) == 4 + 12);
static_assert(StorageOf<std::uint8_t, std::uint8_t>::bytes_of(ElementCount{3}).raw() == 20);
static_assert(StorageOf<std::uint64_t, std::uint32_t>::bytes_of(ElementCount{2}).raw() == 16 + 8 + 8);
static_assert(StorageOf<Line, std::uint32_t>::offset_of<2>(ElementCount{3}) == 192 + 12);
static_assert(StorageOf<Line, std::uint32_t>::bytes_of(ElementCount{3}).raw() == 256);
static_assert(StorageOf<std::uint8_t, std::uint8_t>::alignment == 4);
static_assert(StorageOf<std::uint64_t, std::uint8_t>::alignment == 8 && StorageOf<Line, std::uint8_t>::alignment == 64);

// The facts of a map as a part that holds values.  Its type alone has no count of slots.  The check
// file of foundation/alloc/Demand.h has the bound of a map in an owner that states the most slots.
using WordMap = SlotMap<std::uint64_t, HandleTag, MapBrand>;
static_assert(::foundation::alloc::StatesPlacesOfSize<WordMap> && !::foundation::alloc::StatesPlaces<WordMap>);
static_assert(WordMap::place_facts_of(WordMap::place_size{12})
              == ::foundation::alloc::PlaceFacts{.places = ElementCount{std::size_t{12}}});

}  // namespace detail::slot_map_checks

}  // namespace foundation::core
