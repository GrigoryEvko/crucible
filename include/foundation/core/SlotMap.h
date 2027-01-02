#pragma once

// The slot map of the Region family: a table of values, each behind a key
// that holds the index of its slot and a generation.
//
//   SlotMap<T, Tag, Brand, Generation>
//                       at most a capacity of values of T in slots on the
//                       heap.  The tag names the domain of the keys, such as
//                       the shadow handles of one Vigil, and the brand names
//                       the mint of the map.  So a key of a different domain,
//                       or of a different map of the same domain, does not
//                       compile
//   SlotKey<Tag, Brand> the key of a value: the identity of its map and the
//                       word of its slot.  Only a map of the domain and the
//                       brand builds one, so a key is a fact of its map and
//                       no claim
//   SlotWord<Tag, Brand>
//                       the word of a key: an Id of the domain and the brand,
//                       with the index of the slot in the low 32 bits and the
//                       generation of the slot in the high 32 bits.  A
//                       foreign caller, such as Python, holds it as one
//                       integer.  It names no map
//
// Mint
//   mint_slot_map<T, Tag>(alloc, capacity)
//                       the empty map of capacity slots, in one allocation, with
//                       the fresh brand of the call.  A capacity of zero
//                       allocates nothing.  The third template argument is the
//                       word of a generation: std::uint8_t, std::uint16_t or
//                       std::uint32_t, and std::uint32_t when the call names
//                       none.  A pack refuses each further template argument,
//                       so no caller names the brand
//   mint_member_slot_map<T, Tag, MemberTag>(alloc, capacity)
//                       the same map with the member tag MemberTag as its
//                       brand, for a class that holds the map as a member.
//                       The fourth template argument is the word of a
//                       generation
//   mint_member_slot_map<T, Tag, MemberTag>(alloc, capacity, note)
//                       the same map, or the map of no slots and the reason in
//                       the note when the host refuses the storage
//
// Brands
//   Each call site of mint_slot_map gives its own brand, so the maps of two
//   call sites with one tag take no key of each other.  The maps that one
//   call site gives, such as the maps of two live runs of one function, share
//   the brand, and the type of a key of one of them is the type of a key of
//   the others (the residual of a brand of a call site).
//
//   A class that holds a map as a member names a member tag (ArenaMemberTag
//   of foundation/core/ArenaTag.h): a class that it nests beside the member,
//   with the mark arena_member_brand.  The map carries the mark
//   branded_arena, so the rule brand-escape of the quarantine plugin refuses
//   a tag that does not name exactly one member, and a local or a static
//   object of a map of the tag.  So no second member shares the brand.  Two
//   objects of the class still share the brand, which no type tells apart
//   (the residual of a member brand).  A holder names the key type
//   SlotKey<Tag, MemberTag>.
//
// Identity of a map
//   The brand of a map proves that a key and the map come from one mint site
//   or name one member of one class, and the identity word of a key proves
//   that the key comes from the slots of this one map.
//   A brand is a type, and the two residuals are two live maps of one type.
//   The keys are stored values, so no one frame holds a key from its insert
//   to its last read, and no scope brand stands for the map (the brands of
//   foundation/Brand.h).  So the mint of a map with at least one slot takes
//   one word of the identity counter of the process (foundation/core/
//   Atomic.h), and each key of the map holds that word.  The counter does not
//   wrap, so no two maps have one identity, also not a map and a map that
//   ended.  get and remove compare the identity of the key with the identity
//   of the map one time, and a key of a different map gives no value.  The
//   identity is a part of the slots: a move gives it to the target with the
//   slots, and the source keeps none.  So a key follows its slots, and a key
//   of slots that ended gives no value in each map.  A key compares with ==
//   and has no order, because the identity depends on the order of the mints
//   (DetSafe).  The word of a key has the order of its index and generation.
//
// Operations
//   insert(value)       puts value in a free slot, and gives its key, or
//                       Full<T> when no slot is free.  No allocation: the mint
//                       took the storage of each slot
//   insert_with_key(build)
//                       puts the value that build gives for the key of its
//                       slot in a free slot, and gives the key, or NoFreeSlot.
//                       So a value can hold its own key.  build runs only when
//                       a slot is free, and its gate keeps each change of the
//                       map out of it (the walks)
//   get(key)            the value of key as an Option of a Ref with the fresh
//                       brand of the call, or no value for a key of a
//                       different map and for a key of a value that the map
//                       removed
//   remove(key)         moves the value of key out as an Option<T> and frees
//                       its slot, or gives no value as get does
//   admit(word)         the key of the value that word names in this map, or
//                       no value for a word that names no value of it
//   key.word()          the word of a key, for a foreign caller
//   size(), is_empty()  the count of the values
//   std::move(map).expect_empty(why)
//                       ends an empty map, and ends the process with why when
//                       the map still holds a value.  A map of a linear value
//                       ends here
//   capacity()          the count of the slots of the mint
//   for_each_value(body)
//                       gives each value to body in place, in the order of
//                       the indexes of the slots: T& from a map that is not
//                       const, and T const& from a const map
//   for_each_key(body)  gives the key of each value to body, in the same
//                       order
//
// Walks
//   A walk is a call of a body door, and no caller holds a cursor of a map
//   between two changes of it.  The gate of a walk refuses a body that
//   reaches a map of the slots of its map (ReachesNoSlotMapOf): a capture of
//   the map, of a reference, a pointer or a Ref of it, or of an object that
//   holds one, at each depth.  The gate reads the captures with the walk of
//   the keys of foundation/core/KeyWalk.h, and the state of each map states
//   loan_key_mark, so the walk finds the state of each map that a body
//   reaches.  So no code of a body inserts, removes, assigns or moves the map
//   while its walk runs, and each key of for_each_key names a slot that holds
//   its value.  The gate also refuses a body that reaches an erased object,
//   whose type the walk cannot read (the erased object of
//   foundation/core/Frame.h).
//
//   The state names the value type and the word of a generation, and no tag
//   and no brand.  So the gate refuses more than it must: a body that reaches
//   a second map of the same value type and word, also of a different domain.
//   A body that needs such a map takes the values that it needs before the
//   walk, or collects the keys and does its work with them after the walk.
//
//   A body with no capture reaches each object of static or thread storage
//   duration.  The kind loan-key-static of the rule process-wide-state refuses
//   such an object that reaches the state of a map, in each mode, outside a
//   PROBE region.  A body of for_each_value stores no borrow of a value
//   outside its call (StoresNoBorrowOutside of foundation/core/CaptureStore.h),
//   and the value type reaches no map of its slots and no erased object.  So
//   no borrow of a value outlives its call, and no value gives its map to the
//   body.
//
// Keys
//   A key comes from insert, from for_each_key or from admit of a map, and
//   from no other door: its constructor is private, and its seal refuses a
//   key from bytes.  A word that comes back from outside the program, such as
//   from Python, is outside data.  The caller names the map, and admit checks
//   the word one time: the index is below the count of the slots that a value
//   took at least one time, the generation is a live generation, and it is
//   the generation of the slot.  The key that admit gives holds the identity
//   of that map.  A word names no map, so the boundary finds the map by its
//   own means.
//
// Generation of a slot
//   Each slot holds a SlotGeneration of foundation/core/Generation.h, and
//   that header holds the rule.  A slot holds a value when its generation is
//   live, an odd word.  An insert starts the generation of its slot, and a
//   remove ends it.  Each step adds one, so a key of a removed value never
//   matches its slot again.  Each key holds a LiveGeneration, which is odd
//   and below the largest word, and an index below 0xFFFFFFFF.  So no key is
//   the empty value of an Option of a key.
//
// Free slots
//   The free slots are a stack of indexes, so an insert searches nothing: it
//   takes the last index that a remove freed, or else the first slot that no
//   value took yet.  The stack holds only slots with a free generation: a
//   remove puts an index on it only when the end of the value gives a free
//   generation.  The order of the indexes, the keys and the walk depend only
//   on the order of the calls, never on an address or a hash.
//
// Retired slots
//   A wrap of the generation of a slot would give the generation 1 again: a
//   key of a value that the map removed long ago would then match a new
//   value.  So the remove at the largest live generation retires the slot for
//   ever: the slot holds the retired generation, the largest even word, and
//   its index never goes onto the stack of the free slots.  A slot of a
//   32-bit generation takes 2^31 - 1 values before it retires, and a retired
//   slot costs its bytes and nothing more.  A wider generation would make the
//   word of a key wider than 64 bits.  The test of the retirement uses
//   std::uint8_t, so a slot retires after 127 values.
//
// Code of a value
//   A value can reach its map, through a static map, a Ref or a guard that takes
//   itself out of a registry.  A static map is a finding of loan-key-static
//   outside a PROBE region (the walks).  An insert runs the move of a value,
//   and a remove runs its move and its end.  A slot holds a value, by its
//   generation, only while no such code works on the slot: an insert takes the
//   slot from the free
//   slots before the move and gives it its live generation after the move, and a
//   remove takes the live generation away before the move and frees the slot after
//   the end.  So a get, a walk, an insert or a remove by that code finds live
//   values only, and it takes no slot that the outer door works on.  A move or
//   the end of the map by that code ends the process, because the outer door
//   works on the storage.  The map counts the doors that run such code (the lend
//   count).  A value whose move and end run no code of a caller has no count.
//   The end of a map empties it before it ends a value (the code of an element
//   of foundation/core/Owner.h).
//
// A map owns its slots alone, on the owner core of foundation/core/Owner.h.
// A move gives the slots to the target and leaves the source empty, with no
// slot.  The end of a map ends each value in the order of the slots.  The map
// owns each value of T in its one allocation, and its other arguments are a
// tag, a brand and a word type that name no object, so it states
// by_arguments<0> of foundation/Transfer.h.  A copy
// would allocate with no allocation capability at its call, so a map does not
// copy.  A map of a linear value is linear itself, and it has no move
// assignment, because the assignment drops the values of the target.  A Ref
// of get names its value until a remove of its key or the end of the map,
// as a Ref of a FixedList does.  The slots never move, so no insert ends it.
// It is the one borrow of a map that a caller holds, because a walk gives no
// borrow out of its call (the walks).

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/ArenaTag.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Bits.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Generation.h>
#include <foundation/core/Heap.h>
#include <foundation/core/Id.h>
#include <foundation/core/LendCount.h>
#include <foundation/core/List.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/Number.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/Storage.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>

namespace foundation::core {

// The domain of the keys of the maps of one tag and one brand.
template <class Tag, ::foundation::brand::IsBrand Brand>
struct SlotDomain final {};

// The word of a key of a SlotMap of the domain Tag and the brand Brand: the
// index of the slot in the low 32 bits and its generation in the high 32
// bits.  It names no map (the keys).
template <class Tag, ::foundation::brand::IsBrand Brand>
using SlotWord = Id<SlotDomain<Tag, Brand>, std::uint64_t>;

// The identity of the slots of one map: one run-time id of the process
// (take_identity_word of foundation/core/Atomic.h), or the word zero for a map
// with no slots.  No id is zero, and the ids do not wrap, so no two calls of
// take_next give one word, and none gives zero.  The class is
// trivially copyable, because the state of an owner is (OwnerState of
// foundation/core/Owner.h), and an Identity of foundation/core/Identity.h is
// not.  No Identity and no id of a sole writer has the word of a map.  A
// caller gets the identity of no slots and the identity that no map holds.
// The constructor from a word is private, so no caller makes the identity of
// a map from a number.
class SlotMapIdentity final {
    std::uint64_t word_ = 0;

    constexpr explicit SlotMapIdentity(std::uint64_t word) noexcept : word_{word} {}

public:
    // The identity of no slots.
    constexpr SlotMapIdentity() noexcept = default;

    // A fresh identity.  The cost is the take of one run-time id.
    [[nodiscard]] static SlotMapIdentity take_next() noexcept { return SlotMapIdentity{detail::take_identity_word()}; }

    // The identity that no map holds: the largest word.  A map with no slots
    // holds zero, and the counter does not get to the largest word.
    [[nodiscard]] static constexpr SlotMapIdentity of_no_map() noexcept {
        return SlotMapIdentity{max_of<std::uint64_t>};
    }

    [[nodiscard]] constexpr bool operator==(SlotMapIdentity const& other) const noexcept = default;
};

// The value of a SlotMap: an owned element that moves with no throw, because
// remove moves the value out.
template <class T>
concept SlotMapElement = OwnedElement<T> && std::is_nothrow_move_constructible_v<T>;

// Place is the type of the token of the slots, or the word of a member that tells when
// the block ends (the place and the owner of a member of foundation/core/Storage.h).
template <class T, class Tag, ::foundation::brand::IsBrand Brand, class Generation = std::uint32_t,
          OwnerPlace Place = Alloc>
    requires SlotMapElement<T> && std::is_class_v<Tag> && GenerationWord<Generation>
class SlotMap;

namespace detail {

// The word of the empty value of an Option of a key: each bit.  Its index is
// 0xFFFFFFFF, which is above the index of each key.  Its generation is the
// largest word, which no generation has (foundation/core/Generation.h), so no
// door reads it as a key of a slot in any state.
inline constexpr std::uint64_t empty_slot_word_ = max_of<std::uint64_t>;

// The bits of the index in a key.
inline constexpr unsigned slot_index_bits_ = 32;

}  // namespace detail

// The key of a value of a SlotMap of the domain Tag and the brand Brand: the
// identity of the map and the word of the slot (the identity of a map, the
// keys).  Only a map builds one.  The seal makes the assignment
// user-provided, so std::bit_cast builds no key from bytes.
// The invariant: the identity is the identity of the map that gave the key,
// the index of the word is below the used slots of that map, and the
// generation of the word is a live generation.
//
// Generation of a key
//   The one constructor of a key of a slot takes a LiveGeneration of
//   foundation/core/Generation.h, so the generation of each key is odd and
//   below the largest word by its type.  insert gives the start of the free
//   generation of its slot.  for_each_key gives the generation that the check
//   door try_live() took from the word of a slot, while no change of the map
//   can run (the walks).  admit gives the generation that the check door took
//   from the word.  So no key has the generation of a free slot or of a
//   retired slot.  The empty value of an Option is no key of a slot: only the
//   niche of the key builds it, from the key of the niche protocol, and it
//   holds the word of each bit.
template <class Tag, ::foundation::brand::IsBrand Brand>
class SlotKey final {
    SlotMapIdentity map_{};
    SlotWord<Tag, Brand> word_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <class T, class OtherTag, ::foundation::brand::IsBrand OtherBrand, class Generation, OwnerPlace Place>
        requires SlotMapElement<T> && std::is_class_v<OtherTag> && GenerationWord<Generation>
    friend class SlotMap;

    // The key of the slot index of the map of the identity, whose value has
    // the generation.
    template <GenerationWord Word>
    constexpr SlotKey(SlotMapIdentity map, std::uint32_t index, LiveGeneration<Word> generation) noexcept
        : map_{map}, word_{std::uint64_t{index} | (std::uint64_t{generation.raw()} << detail::slot_index_bits_)} {}

    // The empty value of an Option of a key (niche_empty below).
    constexpr explicit SlotKey(niche_key<SlotKey> const& /*key*/) noexcept
        : map_{SlotMapIdentity::of_no_map()}, word_{detail::empty_slot_word_} {}

public:
    using word_type = SlotWord<Tag, Brand>;

    // The word of the key: its index and its generation, with no identity.
    [[nodiscard]] constexpr SlotWord<Tag, Brand> word() const noexcept { return word_; }

    // The niche of an Option of a SlotKey (the niche protocol of
    // foundation/core/Choice.h): the identity that no map holds and the word
    // of each bit (empty_slot_word_).  No key has that word, because the
    // index of a key is below 0xFFFFFFFF.  No map has that identity, so the
    // empty value is the key of no map, also not of a map with no slots.
    [[nodiscard]] static constexpr SlotKey niche_empty(niche_key<SlotKey> const& key) noexcept { return SlotKey{key}; }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<SlotKey> const& /*key*/) const noexcept {
        return word_.raw() == detail::empty_slot_word_;
    }

    [[nodiscard]] friend constexpr bool operator==(SlotKey const& left, SlotKey const& right) noexcept {
        return left.map_ == right.map_ && left.word_ == right.word_;
    }
};

// The door of a SlotMap to the door of a Ref (the doors of the owners above
// foundation/core/Ref.h).  Its one member is private, and SlotMap is its one
// friend.  The invariant: get() lends the value of a slot only after the
// generation of the slot matches the generation of the key, so the slot holds
// the live value of the key, and the brand is the fresh brand of the call of
// get().  A home owner row of utils/rule-table.txt keeps this definition in
// this header.
class SlotMapRefDoor final : ::foundation::NoObject<SlotMapRefDoor> {
    template <class T, class Tag, ::foundation::brand::IsBrand Brand, class Generation, OwnerPlace Place>
        requires SlotMapElement<T> && std::is_class_v<Tag> && GenerationWord<Generation>
    friend class SlotMap;

    // The live value of a slot, as a Ref of the brand.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

namespace detail {

// The parts of a key: the index of its slot and its generation.
[[nodiscard]] constexpr std::uint32_t slot_index_of_(std::uint64_t key) noexcept {
    return static_cast<std::uint32_t>(key);
}

[[nodiscard]] constexpr std::uint64_t slot_generation_of_(std::uint64_t key) noexcept {
    return key >> slot_index_bits_;
}

// The fatal exit of a move or of the end of a map while a door of it runs the
// code of a value.
[[noreturn]] CRUCIBLE_COLD inline void report_lent_slot_map_change_() noexcept {
    fatal("a move or the end of a SlotMap runs in the code of its value, while a door of the map runs that code");
}

// The count of a map whose value runs no code.  It holds no byte and counts
// nothing.
struct NoSlotMapLends final {
    struct Lend final {};

    [[nodiscard]] static constexpr Lend lend() noexcept { return Lend{}; }
    [[nodiscard]] static constexpr bool is_lent() noexcept { return false; }
};

// The count of the doors of a map of T that run the code of a value (MoveRunsCode
// of foundation/core/Owner.h).  A map of four counts of 32 bits has room for a word
// of 64 bits with no padding.
template <class T>
using SlotMapLends = std::conditional_t<MoveRunsCode<T>, LendCount<std::uint64_t>, NoSlotMapLends>;

// The slots of a SlotMap, which each reader of the map names.  The state of the map
// below adds the facts of the storage and no field, so a walk, a cursor and a gate of a
// map in each place read one type.
//
// The values, the stack of the free indexes and the generations are three runs of
// one allocation, and they are null when the capacity is zero.  The slots below used
// took a value at least one time, so each one has a generation.  A generation is in
// the map as its word: raw() of a generation that a door of the map stored.  So a read
// of it is a read of own data (of_own_word of foundation/core/Generation.h), and the
// stores of the map have the type of a raw generational table.  No code reads a slot
// at or past used.
//
// The stack holds free_count indexes.  live is the count of the values.  identity
// is the identity of the slots, which each key of them holds, and the
// identity of no slots when the capacity is zero.  It is a field of the slots,
// so each change of the slots of a map changes its identity in the same
// write.  lends counts the doors that run the code of a value.
//
// The slots state loan_key_mark (foundation/core/LoanKeyTrait.h), so the walk
// of the keys finds them in each object that holds a map or that points to one:
// the gate of a walk refuses a body that reaches them (the walks of
// foundation/core/SlotMap.h).  The mark is on the slots and not on SlotMap,
// because the rule linear-capture reads a linear class with the mark as a loan
// key, and a map of a linear value is linear.  A mark on the map would hide a
// capture of such a map by reference from that rule.
template <class T, class Generation>
struct[[= ::foundation::core::loan_key_mark{}]] SlotMapSlots {
    T* values = nullptr;
    std::uint32_t* free_stack = nullptr;
    Generation* generations = nullptr;
    std::uint32_t capacity = 0;
    std::uint32_t used = 0;
    std::uint32_t free_count = 0;
    std::uint32_t live = 0;
    SlotMapIdentity identity{};
    [[no_unique_address]] SlotMapLends<T> lends{};

    // Ends the process while a door of the map runs the code of a value.
    static constexpr void refuse_lent_change_(SlotMapSlots const& slots) noexcept {
        if (slots.lends.is_lent()) [[unlikely]] {
            report_lent_slot_map_change_();
        }
    }

    // The door that ends the value in one slot: remove ends the value that it
    // moved out, and the end of the map ends each value that it holds.
    [[= ::foundation::linear::drop_door{}]] static constexpr void end_slot_(T& value) noexcept { value.~T(); }
};

namespace owner {

// The state of a SlotMap: its slots, and the facts of their one block.
template <class T, class Generation, StoragePlace Place>
struct SlotMapState : SlotMapSlots<T, Generation> {
    using owner_state_mark = OwnerStateMark;
    // The storage of a SlotMap: the values from the start, then the stack of the free
    // indexes, then the generations.  The take of a mint and the give at the end of a
    // map read these facts (the facts of foundation/core/Storage.h).
    using facts = SharedRuns<Place, 1, T, std::uint32_t, Generation>;
    // The mint takes one slot for each row, and a remove ends a single value (foundation/core/Storage.h).
    [[nodiscard]] static consteval ElementCount freed_slots_for(ElementCount rows) noexcept { return rows; }

    [[nodiscard]] static constexpr SlotMapState emptied(SlotMapState const& state) noexcept {
        SlotMapState::refuse_lent_change_(state);
        return SlotMapState{};
    }

    // The block of a SlotMap (the blocks of an owner of foundation/core/Storage.h).
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(SlotMapState const& state) noexcept {
        return HeldBlock<facts>{state.values, ElementCount{state.capacity}, {state.free_stack, state.generations}};
    }
    // The state of a block with no value, whose slots have the identity.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr SlotMapState of_block_(HeldBlock<facts> const& block,
                                                                          SlotMapIdentity const& identity) noexcept {
        return SlotMapState{SlotMapSlots<T, Generation>{
            .values = block.first,
            .free_stack = block.others.at(index<0>()),
            .generations = block.others.at(index<1>()),
            .capacity = saturating_narrow<std::uint32_t>(block.count.raw()),
            .identity = identity,
        }};
    }
    [[nodiscard]] static constexpr SlotMapState with_block(SlotMapState const& state, HeldBlock<facts> block) noexcept {
        return of_block_(block, state.identity);
    }

    // Ends each value in the order of the slots.  Complexity: O(used), and nothing for
    // a value whose end has no code.
    static constexpr void end_elements(SlotMapState const& state) noexcept {
        if constexpr (!std::is_trivially_destructible_v<T>) {
            for (std::uint32_t index = 0; index != state.used; ++index) {
                if (SlotGeneration<Generation>::of_own_word(state.generations[index]).is_live()) {
                    SlotMapState::end_slot_(state.values[index]);
                }
            }
        }
    }
    static constexpr void refuse_change(SlotMapState const& state) noexcept {
        SlotMapState::refuse_lent_change_(state);
    }
};

}  // namespace owner

// The fatal exit of a cursor of a walk of a map at its end.
[[noreturn]] CRUCIBLE_COLD inline void report_slot_cursor_at_end_() noexcept {
    fatal("a read or a step through the end cursor of a walk of a SlotMap");
}

}  // namespace detail

// The position of a walk over the slots of a map that hold a value.  It
// holds the index of the next such slot, or the count of the used slots at
// the end.  Yield is a reference to the value: the cursor gives no key.  Only
// for_each_value of the map walks a cursor, so no caller holds one (the
// walks).  A read or a step at the end ends the process in each build.
template <class Element, class Generation, class Yield>
    requires std::same_as<Yield, Element&>
class SlotCursor final {
    Element* values_ = nullptr;
    Generation const* generations_ = nullptr;
    std::uint32_t at_ = 0;
    std::uint32_t used_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <class OtherElement, class OtherGeneration, class OtherYield>
    friend class SlotWalk;

    // The cursor at the first slot of the state that holds a value.
    template <class State>
    constexpr explicit SlotCursor(State const& state) noexcept
        : values_{state.values}, generations_{state.generations}, used_{state.used} {
        skip_free_slots_();
    }

    // Moves to the next slot that holds a value, or to the end.  Complexity:
    // linear in the free slots that it passes.
    CRUCIBLE_INLINE constexpr void skip_free_slots_() noexcept {
        while (at_ != used_ && !SlotGeneration<Generation>::of_own_word(generations_[at_]).is_live()) {
            ++at_;
        }
    }

public:
    [[nodiscard]] CRUCIBLE_INLINE constexpr Yield operator*() const noexcept {
        if (at_ == used_) [[unlikely]] {
            detail::report_slot_cursor_at_end_();
        }
        return values_[at_];
    }

    CRUCIBLE_INLINE constexpr SlotCursor& operator++() noexcept {
        if (at_ == used_) [[unlikely]] {
            detail::report_slot_cursor_at_end_();
        }
        ++at_;
        skip_free_slots_();
        return *this;
    }

    [[nodiscard]] friend constexpr bool operator==(SlotCursor const& left, SlotCursor const& right) noexcept {
        return left.at_ == right.at_;
    }
};

// A walk over the slots of a map that hold a value, in the order of their
// indexes.  It borrows the slots of the map, and only the map builds it, in
// the body of for_each_value (the walks).
template <class Element, class Generation, class Yield>
class SlotWalk final {
    using Cursor = SlotCursor<Element, Generation, Yield>;
    using State = detail::SlotMapSlots<std::remove_const_t<Element>, Generation>;

    State const* state_ = nullptr;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <class T, class Tag, ::foundation::brand::IsBrand Brand, class OtherGeneration, OwnerPlace Place>
        requires SlotMapElement<T> && std::is_class_v<Tag> && GenerationWord<OtherGeneration>
    friend class SlotMap;

    constexpr explicit SlotWalk(State const& state) noexcept : state_{__builtin_addressof(state)} {}

public:
    [[nodiscard]] constexpr Cursor begin() const noexcept { return Cursor{*state_}; }
    [[nodiscard]] constexpr Cursor end() const noexcept {
        Cursor cursor{State{}};
        cursor.values_ = state_->values;
        cursor.generations_ = state_->generations;
        cursor.at_ = state_->used;
        cursor.used_ = state_->used;
        return cursor;
    }
};

// The arguments of mint_slot_map: a value of a map, a class that names the
// domain of the keys, a word of a generation, and the token of a place of storage
// (StoragePlace of foundation/core/Storage.h).
template <class T, class Tag, class Generation, class Marker>
concept CanMintSlotMap =
    SlotMapElement<T> && std::is_class_v<Tag> && GenerationWord<Generation> && StoragePlace<Marker>;

template <class T, class Tag, class Generation = std::uint32_t, class... Refused,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND, class Marker>
    requires(sizeof...(Refused) == 0) && CanMintSlotMap<T, Tag, Generation, Marker>
[[nodiscard]] SlotMap<T, Tag, ::foundation::brand::undeducible_brand_t<Fresh>, Generation, Marker>
mint_slot_map(Marker allocation, Quantity<unit::Element, std::uint32_t> capacity) noexcept;

// The arguments of mint_member_slot_map: the arguments of mint_slot_map, and
// a member tag, which is the brand of the map (the brands).
template <class T, class Tag, class MemberTag, class Generation, class Marker>
concept CanMintMemberSlotMap = CanMintSlotMap<T, Tag, Generation, Marker> && ArenaMemberTag<MemberTag>;

template <class T, class Tag, class MemberTag, class Generation = std::uint32_t, class... Refused, class Marker>
    requires(sizeof...(Refused) == 0) && CanMintMemberSlotMap<T, Tag, MemberTag, Generation, Marker>
[[nodiscard]] SlotMap<T, Tag, MemberTag, Generation, Marker>
mint_member_slot_map(Marker allocation, Quantity<unit::Element, std::uint32_t> capacity) noexcept;

template <class T, class Tag, class MemberTag, class Generation = std::uint32_t, class... Refused, class Marker>
    requires(sizeof...(Refused) == 0) && CanMintMemberSlotMap<T, Tag, MemberTag, Generation, Marker>
[[nodiscard]] SlotMap<T, Tag, MemberTag, Generation, Marker>
mint_member_slot_map(Marker allocation, Quantity<unit::Element, std::uint32_t> capacity, TakeNote& note) noexcept;

// True when no value of Root reaches the slots of a SlotMap of the value T and
// the word Generation (the walks): no part of it, by value, through a
// reference, a pointer, a borrow, a base or a type argument, at each depth, is such
// slots.  The walk of the keys of foundation/core/KeyWalk.h reads Root, and it
// finds the slots by their loan_key_mark.  The concept takes the types alone, so
// the compiler keeps one answer for each root.  Complexity: linear in the
// distinct types that Root reaches, at compile time only.
template <class Root, class T, class Generation>
concept ReachesNoSlotMapOf =
    !detail::reaches_loan_key_(^^std::remove_cvref_t<Root>, std::meta::dealias(^^detail::SlotMapSlots<T, Generation>));

// The reach gates of a walk of a map of the value T and the word Generation:
// Root reaches no state of such a map, and no erased object, whose type the
// walk cannot read (the walks).  A walk asks it of its body, and
// for_each_value asks it of the value type too.
template <class Root, class T, class Generation>
concept SlotWalkReach = ReachesNoSlotMapOf<Root, T, Generation> && ReachesNoErasedObject<Root>;

// A body of for_each_key: it takes a key with no throw, and it gives nothing.
template <class Body, class Key>
concept SlotKeyBody = requires(Body& body, Key key) {
    { body(key) } noexcept -> std::same_as<void>;
};

namespace detail {

// The value of a slot as for_each_value lends it: const when it can keep a borrow of a
// local of the body.
template <class T>
using slot_lent_value_t = std::conditional_t<LentElement<T>, T, T const>;

}  // namespace detail

// A body of for_each_value: it takes the value with no throw, and it gives
// nothing, so no reference to the value leaves the call through its result.
template <class Body, class Value>
concept SlotValueBody = requires(Body& body, Value& value) {
    { body(value) } noexcept -> std::same_as<void>;
};

// A build of insert_with_key: it takes the key of the slot of the value as an
// rvalue with no throw, and it gives the value as a prvalue, which the door puts
// in the slot with no move.  The rvalue ends with the call, so the rule
// view-escape refuses a value that borrows its key, and a value holds a copy.
template <class Build, class Key, class T>
concept SlotKeyBuild = requires(Build&& build, Key key) {
    { static_cast<Build&&>(build)(static_cast<Key&&>(key)) } noexcept -> std::same_as<T>;
};

// The error of insert_with_key: each slot holds a value.  The build did not
// run, so the error holds no value.
enum class NoFreeSlot : std::uint8_t {
    each_slot_holds_a_value = 1,
};

// The reason of the reach twin of insert_with_key: the build reaches a map of
// the slots of its map, or an erased object (SlotWalkReach).
#define CRUCIBLE_SLOT_BUILD_REACH_REFUSAL                                                                        \
    "a build of insert_with_key reaches a SlotMap of the same value type and generation word, or an erased "     \
    "object, so code in the build could insert, remove, assign or move the map while the slot of the build has " \
    "no value: capture only what the build reads, and change the map before or after the insert"

// The reason of the reach twin of a walk of a SlotMap: the body reaches a map
// of the slots of its map, or an erased object (SlotWalkReach).
#define CRUCIBLE_SLOT_WALK_BODY_REFUSAL                                                                           \
    "a body of a walk of a SlotMap reaches a SlotMap of the same value type and generation word, or an erased "   \
    "object, so code in the body could insert, remove, assign or move the map while the walk runs: capture only " \
    "what the body reads, collect the keys, and change the map before or after the walk"

// The reason of the value twin of for_each_value: the value type reaches a map
// of its slots, or an erased object, so the body could reach the map through
// the value that it gets.
#define CRUCIBLE_SLOT_WALK_VALUE_REFUSAL                                                                            \
    "the value of a SlotMap reaches a SlotMap of the same value type and generation word, or an erased object, so " \
    "a body of for_each_value could change the map through the value that it gets: walk the keys with "             \
    "for_each_key, and read each value with get"

template <class T, class Tag, ::foundation::brand::IsBrand Brand, class Generation, OwnerPlace Place>
    requires SlotMapElement<T> && std::is_class_v<Tag> && GenerationWord<Generation>
class [[nodiscard]][[= ::foundation::linear::linear_when<::foundation::linear::is_linear_type(^^T)>]]
                   [[= ::foundation::lifetime::no_start_over_bytes{}]][[= ::foundation::brand::branded_arena{}]]
                   [[= ::foundation::transfer::by_arguments<0>{}]] SlotMap final
    : public OwnerCore<detail::owner::SlotMapState<T, Generation, detail::block_place_t<Place>>,
                       SlotMap<T, Tag, Brand, Generation, Place>> {
    using State = detail::owner::SlotMapState<T, Generation, detail::block_place_t<Place>>;
    using Core = OwnerCore<State, SlotMap>;

    // The empty slots of the block of a mint, with a fresh identity.  The core builds the
    // state in its field (the copy of a state of foundation/core/Owner.h).  Only the
    // mints call it.
    [[nodiscard]] CRUCIBLE_INLINE explicit SlotMap(detail::HeldBlock<typename State::facts> const& block) noexcept
        : Core{[&block] noexcept { return State::of_block_(block, SlotMapIdentity::take_next()); }} {}

    // The empty map of slots slots: one allocation of the values, the stack
    // of the free indexes and the generations.  No slot holds a value, and no
    // byte of a slot is read before an insert writes it, so each slot of the
    // values is poisoned (the spare storage of Heap.h).  A count of zero
    // allocates nothing.  The two mints call it.  It inlines into each mint:
    // when GCC 16 at -O3 keeps it apart, the empty map of a count of zero
    // reaches an inlined insert, and -Wstringop-overflow refuses a write
    // through its null generations that no path takes.  Complexity: one
    // allocation.
    [[nodiscard]] CRUCIBLE_INLINE static SlotMap build_slots_(Place const& allocation, std::uint32_t slots) noexcept {
        using Facts = typename State::facts;
        if (slots == 0) {
            return SlotMap{};
        }
        detail::HeldBlock<Facts> const block = detail::take_storage_<Facts>(
            allocation, Facts::count::check(slots).expect("the slots of a SlotMap are a layout"));
        detail::poison_slots_(block.first, slots);
        return SlotMap{block};
    }

    // The same map, or the map of no slots and the reason in the note when the host
    // refuses the storage.  A note that holds a refusal already gives the map of no
    // slots with no take.  Complexity: one allocation.
    [[nodiscard]] static SlotMap build_slots_noting_(Place const& allocation, std::uint32_t slots,
                                                     TakeNote& note) noexcept {
        using Facts = typename State::facts;
        if (slots == 0 || note.refusal().is_some()) {
            return SlotMap{};
        }
        auto taken = detail::try_take_storage_<Facts>(
            allocation, Facts::count::check(slots).expect("the slots of a SlotMap are a layout"));
        if (taken.is_err_and([&note](::foundation::alloc::AllocError refusal) noexcept {
                note.keep(refusal);
                return true;
            })) {
            return SlotMap{};
        }
        detail::HeldBlock<Facts> const block = std::move(taken).value_or(detail::HeldBlock<Facts>{});
        detail::poison_slots_(block.first, slots);
        return SlotMap{block};
    }

    template <class OtherT, class OtherTag, class OtherGeneration, class... Refused, ::foundation::brand::IsBrand Fresh,
              class Marker>
        requires(sizeof...(Refused) == 0) && CanMintSlotMap<OtherT, OtherTag, OtherGeneration, Marker>
    friend SlotMap<OtherT, OtherTag, ::foundation::brand::undeducible_brand_t<Fresh>, OtherGeneration, Marker>
    mint_slot_map(Marker allocation, Quantity<unit::Element, std::uint32_t> capacity) noexcept;

    template <class OtherT, class OtherTag, class MemberTag, class OtherGeneration, class... Refused, class Marker>
        requires(sizeof...(Refused) == 0) && CanMintMemberSlotMap<OtherT, OtherTag, MemberTag, OtherGeneration, Marker>
    friend SlotMap<OtherT, OtherTag, MemberTag, OtherGeneration, Marker>
    mint_member_slot_map(Marker allocation, Quantity<unit::Element, std::uint32_t> capacity) noexcept;

    template <class OtherT, class OtherTag, class MemberTag, class OtherGeneration, class... Refused, class Marker>
        requires(sizeof...(Refused) == 0) && CanMintMemberSlotMap<OtherT, OtherTag, MemberTag, OtherGeneration, Marker>
    friend SlotMap<OtherT, OtherTag, MemberTag, OtherGeneration, Marker>
    mint_member_slot_map(Marker allocation, Quantity<unit::Element, std::uint32_t> capacity, TakeNote& note) noexcept;

    // The live generation of the value that word names, or no value when the
    // slot of word does not hold the value of word.  A word is outside data,
    // so each fact has its test: the index is below the used slots, the
    // generation of the word is a live generation (the check door of
    // LiveGeneration: an odd word below the largest word of the generation),
    // and it is the generation of the slot.  Three compares and one test of a
    // bit.  The tests of the check door read the word, and they come before
    // the load of the generation.  So each test is its own branch, and
    // -fharden-compares adds no second compare.  A test of the bit of the
    // loaded generation after the compare makes GCC join the two tests into
    // one value, and the flag then computes the compare two times.
    [[nodiscard]] constexpr Option<LiveGeneration<Generation>> names_value_(SlotWord<Tag, Brand> word) const noexcept {
        using Named = Option<LiveGeneration<Generation>>;
        std::uint32_t const index = detail::slot_index_of_(word.raw());
        if (index >= this->state_.used) {
            return Named{none};
        }
        for (LiveGeneration<Generation> const claimed :
             LiveGeneration<Generation>::check(detail::slot_generation_of_(word.raw()))) {
            if (claimed.raw() == this->state_.generations[index]) {
                return Named::some(claimed);
            }
        }
        return Named{none};
    }

    // True when key is a key of the slots of this map, and its slot holds its
    // value.  The compare of the identity comes first: a key of a different
    // map, and a key of slots that ended, gives false with no read of a slot.
    // A map with no slots has the identity of no slots, which no key holds.
    // The generation of a key is a LiveGeneration (the constructor of
    // SlotKey), so a slot with the generation of the key holds a value, and
    // this door does not test the low bit.  A free slot and a retired slot
    // have an even generation, which no key has.  The index of a key of these slots is
    // below the used slots (the invariant of SlotKey), and no door lowers the
    // used slots, so this door does not compare the index with them.  The
    // identity and the used slots are fields of one state, so no map holds
    // the identity of slots with the count of different slots.  Two compares:
    // the identity, and the generation of the slot.
    [[nodiscard]] constexpr bool holds_(SlotKey<Tag, Brand> const& key) const noexcept {
        if (!(key.map_ == this->state_.identity)) {
            return false;
        }
        // The generation of a key came from a Generation, so the compare takes
        // the width of a Generation.  A compare in 64 bits makes GCC widen
        // the slot generation through a vector register and spill the
        // generation of the key to the stack.
        std::uint64_t const word = key.word_.raw();
        Generation const held = this->state_.generations[detail::slot_index_of_(word)];
        return static_cast<Generation>(detail::slot_generation_of_(word)) == held;
    }

    // The value of a slot that holds_ or names_value_ admitted.  The map has
    // at least one slot, so the mint gave the values a pointer that is not
    // null.  The assume reads a local pointer, so the Option of a Ref needs
    // no test of its niche, as window() of a View does.  A storage door: the
    // values are in the storage that the map owns.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T*
        slot_of_(SlotWord<Tag, Brand> word) const noexcept {
        T* const value = this->state_.values + detail::slot_index_of_(word.raw());
        [[assume(value != nullptr)]];
        return value;
    }

public:
    using element_type = T;
    using key_type = SlotKey<Tag, Brand>;

    // The facts of a map of so many slots as a part that holds values (foundation/alloc/PlaceFacts.h).
    // One owner inserts and removes, and each value ends at a time of its own.  An insert with no free
    // slot gives the value back.
    using place_size = Quantity<unit::Element, std::uint32_t>;
    [[nodiscard]] static constexpr ::foundation::alloc::PlaceFacts place_facts_of(place_size slots) noexcept {
        return ::foundation::alloc::PlaceFacts{
            .places = ElementCount{std::size_t{slots.raw()}},
            .order = ::foundation::alloc::EndOrder::none,
            .when_full = ::foundation::alloc::FullAnswer::refuses,
        };
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;

    // The most bytes of the heap of the one block of so many slots, with no block of a value.
    [[nodiscard]] static constexpr ByteCount most_block_bytes(place_size slots) noexcept {
        return ::foundation::alloc::block_bytes(State::facts::bytes_of(ElementCount{std::size_t{slots.raw()}}));
    }

    // The empty map of no slot.  It holds no storage, and each insert gives
    // Full.
    [[nodiscard]] constexpr SlotMap() noexcept = default;

    // The core of foundation/core/Owner.h gives the moves and the end of a
    // map.  The assignment ends each value that this map holds after it takes
    // the slots of other, so other can live in one of those values.  The
    // assignment drops the values, so a map of a linear value has none.
    [[nodiscard]] constexpr SlotMap(SlotMap&&) noexcept
        requires(!StayingPlace<Place>)
    = default;
    constexpr SlotMap& operator=(SlotMap&&) noexcept
        requires(DroppablePayload<T> && !StayingPlace<Place>)
    = default;
    SlotMap& operator=(SlotMap&&)
        requires(!DroppablePayload<T>)
    = delete("an assignment drops the values that the SlotMap holds, and a linear value must not be dropped: build "
             "a new SlotMap instead");

    SlotMap(SlotMap const&) = delete("a copy of a SlotMap allocates, and no allocation capability shows at a copy");
    SlotMap& operator=(SlotMap const&) = delete("a copy of a SlotMap allocates, and no allocation capability shows at "
                                                "a copy");

    CRUCIBLE_OWNER_OF_A_MEMBER(SlotMap, SlotMap<T, Tag, Brand, Generation, End>);

    [[nodiscard]] constexpr std::size_t size() const noexcept { return this->state_.live; }
    [[nodiscard]] constexpr bool is_empty() const noexcept { return this->state_.live == 0; }

    // The end of an empty map that the caller gives up: the process ends
    // with the reason when the map still holds a value.  A map of a linear
    // value ends here after the caller gives each value to its consumer, as
    // an empty Option ends at expect_none.  One compare.
    constexpr void expect_empty(Fmt<> why) && noexcept
        requires StoragePlace<Place>
    {
        if (this->state_.live != 0) [[unlikely]] {
            fatal(why);
        }
    }

    [[nodiscard]] constexpr Quantity<unit::Element, std::uint32_t> capacity() const noexcept {
        return Quantity<unit::Element, std::uint32_t>{this->state_.capacity};
    }

    // Puts value in a free slot (the free slots), and gives its key, or
    // Full<T> when no slot is free.  For a linear T the Full holds the value.
    // No allocation and no search.
    [[nodiscard]] constexpr Result<SlotKey<Tag, Brand>, Full<T>> insert(T value) & noexcept {
        State& state = this->state_;
        std::uint32_t index = 0;
        if (state.free_count != 0) {
            --state.free_count;
            index = state.free_stack[state.free_count];
        } else if (state.used != state.capacity) {
            index = state.used;
            state.generations[index] = FreeGeneration<Generation>{}.raw();
            ++state.used;
        } else [[unlikely]] {
            if constexpr (::foundation::linear::is_linear_type(^^T)) {
                return err(Full<T>{static_cast<T&&>(value)});
            } else {
                return err(Full<T>{});
            }
        }
        detail::unpoison_slots_(state.values + index, 1);
        {
            [[maybe_unused]] auto const lend = state.lends.lend();
            ::new(static_cast<void*>(state.values + index)) T(static_cast<T&&>(value));
        }
        // The slot is free, and this read is a read of own data.  An index of
        // the stack names a slot with a free generation (the free slots), and
        // a slot that no value took got the free generation above.  The code
        // of the value changed no slot that is off the stack and holds no
        // value (the code of a value).  So the start tests nothing.
        LiveGeneration<Generation> const generation =
            SlotGeneration<Generation>::of_own_word(state.generations[index]).free_of_own_slot().started();
        state.generations[index] = generation.raw();
        ++state.live;
        // The key has the three facts of its invariant: the identity of the
        // slots of this map, an index below the used slots and a live
        // generation.
        return SlotKey<Tag, Brand>{state.identity, index, generation};
    }
    void insert(T) && = delete("an insert into a temporary SlotMap gives a key of a map that the full expression ends");

    // Puts the value that build gives for the key of its slot in a free slot
    // (the free slots), and gives that key, or NoFreeSlot when each slot
    // holds a value.  So a value can hold its own key.  build runs one time,
    // and only when a slot is free, so the error holds no value, also for a
    // linear T.  The slot leaves the free slots before build runs, and it gets
    // its live generation after the value is in place (the code of a value).
    // The gate refuses a build that reaches a map of the slots of this map or
    // an erased object, so no code of build changes the map.  build holds no
    // linear value by value: the door does not call it when no slot is free,
    // and a linear capture would end with no consume.  The key holds the
    // three facts of its invariant, as the key of insert does.  No allocation
    // and no search.
    template <class Build>
        requires SlotKeyBuild<Build, SlotKey<Tag, Brand>, T> && ::foundation::linear::HoldsNoLinearValue<Build>
              && SlotWalkReach<Build, T, Generation>
    [[nodiscard]] constexpr Result<SlotKey<Tag, Brand>, NoFreeSlot> insert_with_key(Build&& build) & noexcept {
        State& state = this->state_;
        std::uint32_t index = 0;
        if (state.free_count != 0) {
            --state.free_count;
            index = state.free_stack[state.free_count];
        } else if (state.used != state.capacity) {
            index = state.used;
            state.generations[index] = FreeGeneration<Generation>{}.raw();
            ++state.used;
        } else [[unlikely]] {
            return err(NoFreeSlot::each_slot_holds_a_value);
        }
        // The slot is free, and this read is a read of own data, as in insert.
        LiveGeneration<Generation> const generation =
            SlotGeneration<Generation>::of_own_word(state.generations[index]).free_of_own_slot().started();
        SlotKey<Tag, Brand> const key{state.identity, index, generation};
        detail::unpoison_slots_(state.values + index, 1);
        {
            [[maybe_unused]] auto const lend = state.lends.lend();
            ::new(static_cast<void*>(state.values + index))
                T(::foundation::linear::call_lent(static_cast<Build&&>(build), SlotKey<Tag, Brand>{key}));
        }
        state.generations[index] = generation.raw();
        ++state.live;
        return key;
    }
    template <class Build>
        requires SlotKeyBuild<Build, SlotKey<Tag, Brand>, T> && (!::foundation::linear::HoldsNoLinearValue<Build>)
    void insert_with_key(Build&& /*build*/) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Build>
        requires SlotKeyBuild<Build, SlotKey<Tag, Brand>, T> && ::foundation::linear::HoldsNoLinearValue<Build>
                  && (!SlotWalkReach<Build, T, Generation>)
    void insert_with_key(Build&& /*build*/) & = delete(CRUCIBLE_SLOT_BUILD_REACH_REFUSAL);
    template <class Build>
    void insert_with_key(Build&& /*build*/) && = delete("an insert into a temporary SlotMap gives a key of a map that "
                                                        "the full expression ends");

    // The value of key, as an Option of a Ref with the fresh brand of the
    // call, or no value when the slot of key does not hold the value of key
    // (the keys).  The pack refuses each explicit argument, and the result
    // type holds the brand in undeducible_brand_t.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    [[nodiscard]] constexpr Option<Ref<T, ::foundation::brand::undeducible_brand_t<Fresh>>>
    get(SlotKey<Tag, Brand> key) & noexcept {
        if (!holds_(key)) {
            return Option<Ref<T, Fresh>>{none};
        }
        return Option<Ref<T, Fresh>>::some(SlotMapRefDoor::lend_<Fresh>(*slot_of_(key.word_)));
    }
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    [[nodiscard]] constexpr Option<Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>>
    get(SlotKey<Tag, Brand> key) const& noexcept {
        if (!holds_(key)) {
            return Option<Ref<T const, Fresh>>{none};
        }
        T const& value = *slot_of_(key.word_);
        return Option<Ref<T const, Fresh>>::some(SlotMapRefDoor::lend_<Fresh>(value));
    }
    void
    get(SlotKey<Tag, Brand>) && = delete("a value of a temporary SlotMap dangles at the end of the full expression");
    void get(SlotKey<Tag, Brand>) const&& =
        delete("a value of a temporary SlotMap dangles at the end of the full expression");

    // Moves the value of key out, and frees its slot: the generation of the
    // slot ends before the move, and its index goes onto the stack of the free
    // slots after the end of the moved-from value (the code of a value).  The
    // slot is then poisoned (the spare storage of Heap.h).  At the largest
    // live generation the slot retires (the retired slots).  No value for a
    // key that the slot does not hold.
    [[nodiscard]] constexpr Option<T> remove(SlotKey<Tag, Brand> key) & noexcept {
        if (!holds_(key)) {
            return Option<T>{none};
        }
        State& state = this->state_;
        std::uint32_t const index = detail::slot_index_of_(key.word_.raw());
        // The slot holds a value, and this read is a read of own data:
        // holds_ found the generation of the slot equal to the generation of
        // the key, which is a live generation (the constructor of SlotKey).
        LiveGeneration<Generation> const generation =
            SlotGeneration<Generation>::of_own_word(state.generations[index]).live_of_own_slot();
        state.generations[index] = generation.ended().raw();
        --state.live;
        [[maybe_unused]] auto const lend = state.lends.lend();
        Option<T> result = Option<T>::some(static_cast<T&&>(*slot_of_(key.word_)));
        State::end_slot_(*slot_of_(key.word_));
        detail::poison_slots_(state.values + index, 1);
        // Only a slot with a free generation goes onto the stack, so an
        // insert starts no retired slot (the free slots).
        if (generation.freed().is_some()) [[likely]] {
            state.free_stack[state.free_count] = index;
            ++state.free_count;
        }
        return result;
    }

    // The key of the value that word names in this map, or no value when the
    // slot of word does not hold the value of word (the keys).  A word is
    // outside data, so this door checks it one time: the range of the index,
    // the live generation and the generation of the slot (names_value_).  The
    // key holds the identity of this map.  A word names no map, so a word of
    // a key of a different map of the type gives a key of this map when a
    // slot of this map has its index and its generation.
    [[nodiscard]] constexpr Option<SlotKey<Tag, Brand>> admit(SlotWord<Tag, Brand> word) const& noexcept {
        for (LiveGeneration<Generation> const generation : names_value_(word)) {
            return Option<SlotKey<Tag, Brand>>::some(
                SlotKey<Tag, Brand>{this->state_.identity, detail::slot_index_of_(word.raw()), generation});
        }
        return Option<SlotKey<Tag, Brand>>{none};
    }
    void admit(SlotWord<Tag, Brand>) const&& =
        delete("a key of a temporary SlotMap names slots that the full expression ends");

    // The walk of the values: body gets each value in place, in the order of
    // the slots, as T& (the walks).  The gate keeps each change of the map out
    // of body, body stores no borrow outside its call and keeps none for its next
    // call, and the value reaches no map of its slots.  So each reference that body gets
    // names a live value for the whole call.  body holds no linear value by
    // value, because the walk calls it with no consume.  Complexity: linear in
    // the used slots.
    //
    // The twins test the gates in one order: the linear value, the reach of
    // the body, the reach of the value, and the store of a borrow.  A body that
    // holds the map by a reference that is not const also fails the store
    // gate, because the map holds pointers, so the reach comes first and gives
    // its own reason.
    template <class Body>
        requires SlotValueBody<Body, T> && ::foundation::linear::HoldsNoLinearValue<Body>
              && SlotWalkReach<Body, T, Generation> && SlotWalkReach<T, T, Generation>
              && RepeatGates<Body, detail::slot_lent_value_t<T>&> && (LentElement<T> || SlotValueBody<Body, T const>)
    constexpr void for_each_value(Body&& body) & noexcept {
        using Lent = detail::slot_lent_value_t<T>;
        for (Lent& value : SlotWalk<Lent, Generation, Lent&>{this->state_}) {
            ::foundation::linear::call_lent(static_cast<repeat_body_t<Body, Lent&>&>(body), value);
        }
    }
    template <class Body>
        requires SlotValueBody<Body, T> && (!::foundation::linear::HoldsNoLinearValue<Body>)
    void for_each_value(Body&& /*body*/) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires SlotValueBody<Body, T> && ::foundation::linear::HoldsNoLinearValue<Body>
                  && (!SlotWalkReach<Body, T, Generation>)
    void for_each_value(Body&& /*body*/) & = delete(CRUCIBLE_SLOT_WALK_BODY_REFUSAL);
    template <class Body>
        requires SlotValueBody<Body, T> && ::foundation::linear::HoldsNoLinearValue<Body>
                  && SlotWalkReach<Body, T, Generation> && (!SlotWalkReach<T, T, Generation>)
    void for_each_value(Body&& /*body*/) & = delete(CRUCIBLE_SLOT_WALK_VALUE_REFUSAL);
    template <class Body>
        requires SlotValueBody<Body, T> && ::foundation::linear::HoldsNoLinearValue<Body>
                  && SlotWalkReach<Body, T, Generation> && SlotWalkReach<T, T, Generation>
                  && (!RepeatGates<Body, detail::slot_lent_value_t<T>&>
                      || (!LentElement<T> && !SlotValueBody<Body, T const>))
    void for_each_value(Body&& /*body*/) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // The walk of the values of a const map: body gets each value in place as
    // T const&, with the gates of the walk above, in the same order.
    template <class Body>
        requires SlotValueBody<Body, T const> && ::foundation::linear::HoldsNoLinearValue<Body>
              && SlotWalkReach<Body, T, Generation> && SlotWalkReach<T, T, Generation> && RepeatGates<Body, T const&>
    constexpr void for_each_value(Body&& body) const& noexcept {
        for (T const& value : SlotWalk<T const, Generation, T const&>{this->state_}) {
            ::foundation::linear::call_lent(static_cast<repeat_body_t<Body, T const&>&>(body), value);
        }
    }
    template <class Body>
        requires SlotValueBody<Body, T const> && (!::foundation::linear::HoldsNoLinearValue<Body>)
    void for_each_value(Body&& /*body*/) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires SlotValueBody<Body, T const> && ::foundation::linear::HoldsNoLinearValue<Body>
                  && (!SlotWalkReach<Body, T, Generation>)
    void for_each_value(Body&& /*body*/) const& = delete(CRUCIBLE_SLOT_WALK_BODY_REFUSAL);
    template <class Body>
        requires SlotValueBody<Body, T const> && ::foundation::linear::HoldsNoLinearValue<Body>
                  && SlotWalkReach<Body, T, Generation> && (!SlotWalkReach<T, T, Generation>)
    void for_each_value(Body&& /*body*/) const& = delete(CRUCIBLE_SLOT_WALK_VALUE_REFUSAL);
    template <class Body>
        requires SlotValueBody<Body, T const> && ::foundation::linear::HoldsNoLinearValue<Body>
                  && SlotWalkReach<Body, T, Generation> && SlotWalkReach<T, T, Generation>
                  && (!RepeatGates<Body, T const&>)
    void for_each_value(Body&& /*body*/) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
    void for_each_value(Body&& /*body*/) && = delete("a value of a temporary SlotMap ends at the end of the full "
                                                     "expression");
    template <class Body>
    void for_each_value(Body&& /*body*/) const&& = delete("a value of a temporary SlotMap ends at the end of the "
                                                          "full expression");

    // The walk of the keys: body gets the key of each value, in the order of
    // the slots (the walks).  The gate keeps each change of the map out of
    // body, so the walk reads the slots of the state one time, and each key
    // names a slot that holds its value for the whole walk.  The check door
    // try_live() of the word of each slot gives the live generation of its
    // key, and a free and a retired slot give no key.  body holds no linear
    // value by value, because the walk calls it with no consume.  Complexity:
    // linear in the used slots.
    template <class Body>
        requires SlotKeyBody<Body, SlotKey<Tag, Brand>> && ::foundation::linear::HoldsNoLinearValue<Body>
              && SlotWalkReach<Body, T, Generation>
    constexpr void for_each_key(Body&& body) const& noexcept {
        Generation const* const generations = this->state_.generations;
        SlotMapIdentity const identity = this->state_.identity;
        std::uint32_t const used = this->state_.used;
        for (std::uint32_t index = 0; index != used; ++index) {
            auto const give_key = [&body, identity, index](LiveGeneration<Generation> generation) noexcept {
                ::foundation::linear::call_lent(body, SlotKey<Tag, Brand>{identity, index, generation});
            };
            SlotGeneration<Generation>::of_own_word(generations[index]).try_live().match(give_key, [] noexcept {});
        }
    }
    template <class Body>
        requires SlotKeyBody<Body, SlotKey<Tag, Brand>> && (!::foundation::linear::HoldsNoLinearValue<Body>)
    void for_each_key(Body&& /*body*/) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires SlotKeyBody<Body, SlotKey<Tag, Brand>> && ::foundation::linear::HoldsNoLinearValue<Body>
                  && (!SlotWalkReach<Body, T, Generation>)
    void for_each_key(Body&& /*body*/) const& = delete(CRUCIBLE_SLOT_WALK_BODY_REFUSAL);
    template <class Body>
    void for_each_key(Body&& /*body*/) const&& = delete("a key of a temporary SlotMap names slots that the full "
                                                        "expression ends");
};

// The empty map of capacity slots, in one allocation (build_slots_), with the
// fresh brand of the call (the brands).  A capacity of zero allocates
// nothing.  Complexity: one allocation.
template <class T, class Tag, class Generation, class... Refused, ::foundation::brand::IsBrand Fresh, class Marker>
    requires(sizeof...(Refused) == 0) && CanMintSlotMap<T, Tag, Generation, Marker>
[[nodiscard]] SlotMap<T, Tag, ::foundation::brand::undeducible_brand_t<Fresh>, Generation, Marker>
mint_slot_map(Marker allocation, Quantity<unit::Element, std::uint32_t> capacity) noexcept {
    return SlotMap<T, Tag, Fresh, Generation, Marker>::build_slots_(allocation, capacity.raw());
}

// The empty map of capacity slots, in one allocation (build_slots_), with the
// member tag MemberTag as its brand, for the one member of the class that
// nests the tag (the brands).  The rule brand-escape refuses each other
// object of the map type.  A capacity of zero allocates nothing.
// Complexity: one allocation.
template <class T, class Tag, class MemberTag, class Generation, class... Refused, class Marker>
    requires(sizeof...(Refused) == 0) && CanMintMemberSlotMap<T, Tag, MemberTag, Generation, Marker>
[[nodiscard]] SlotMap<T, Tag, MemberTag, Generation, Marker>
mint_member_slot_map(Marker allocation, Quantity<unit::Element, std::uint32_t> capacity) noexcept {
    return SlotMap<T, Tag, MemberTag, Generation, Marker>::build_slots_(allocation, capacity.raw());
}

// The same map for an owner whose caller goes on when the host has no memory.  After a
// refusal the note holds the reason, and the map has no slots (TakeNote of
// foundation/core/Storage.h).  Complexity: one allocation.
template <class T, class Tag, class MemberTag, class Generation, class... Refused, class Marker>
    requires(sizeof...(Refused) == 0) && CanMintMemberSlotMap<T, Tag, MemberTag, Generation, Marker>
[[nodiscard]] SlotMap<T, Tag, MemberTag, Generation, Marker>
mint_member_slot_map(Marker allocation, Quantity<unit::Element, std::uint32_t> capacity, TakeNote& note) noexcept {
    return SlotMap<T, Tag, MemberTag, Generation, Marker>::build_slots_noting_(allocation, capacity.raw(), note);
}

}  // namespace foundation::core
