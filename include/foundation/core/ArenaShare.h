#pragma once

// The share of an arena that ends with its last holder, and the slot that keeps one.
//
//   ArenaKept<T, Tag>              an owner of one share of a shared arena of the tag, which
//                                  names one object T of that arena
//     kept.ref()                   the object, as a Ref<T, Tag>
//     kept.another()               one more ArenaKept of the object
//   KeptSlot<T, Tag>               a slot in an object of a BumpArena, which one publisher fills
//                                  with an ArenaKept
//     slot.publish(kept)           gives the share to the slot
//     slot.observe()               the object, or no value before the publish
//     slot.another()               one more ArenaKept of the object, or no value
//   kept_slot_key<Holder, Tag>     the key of the constructor of a slot, which only a member of the
//                                  holder builds
//   HoldsKeptSlot<T>               true for a class with a KeptSlot in it
//
// A table on the heap, such as a cache, holds its shares in the words of
// foundation/core/KeptWord.h.
//
// Only the make of a SharedArena builds an ArenaKept (foundation/core/SharedArena.h).  So the
// type proves that the object and the share belong together, and no check of the run compares
// two arenas of one tag.
//
// Life
//   A shared arena is open while one share of it is out.  Its writer holds one share, each
//   ArenaKept holds one, and each filled KeptSlot holds one.  The end of the last share ends the
//   arena.  So a holder of an ArenaKept keeps the object, and the order in which the holders end
//   does not matter.
//   An arena ends no object, so a slot in an object of a BumpArena has no end of its own.  The
//   make of the BumpArena puts each slot of the new object on a list, and the end of the
//   BumpArena releases the share of each filled slot (foundation/core/BumpArena.h).  A slot in a
//   different place would keep its share for ever, so only such an object holds one (KeptSlot).
//   A Ref out of ref() or observe() is a borrow.  It holds no share, so it is good while the
//   ArenaKept, or the arena of the slot, lives.  Known limit: the compiler does not refuse a View
//   that the program takes through a temporary Ref and reads after the end of the share.
//
// Count
//   The count of an arena has 64 bits.  A thread that takes one share each nanosecond needs more
//   than 500 years to wrap it, so no code tests for that.
//   A share comes only from a holder of a share.  So the count of an arena with a holder is above
//   zero, and nobody can take a share from an arena at its end.  No door gives a share from a Ref.
//   Each step of the count is one atomic addition with acquire and release.  So each holder ends
//   its reads before the thread of the last share ends the arena.
//
// Fork
//   A child of a fork has the count of its parent and one of its threads.  The shares of the
//   threads that the child does not have never come back there.  So the arena stays open in the
//   child, which costs its bytes, and no release in the child ends it too early.  A fork between
//   two releases of the parent changes nothing in the parent.
//
// Threads
//   Each thread can take, move and end a share.  So T is a const object that two threads can read,
//   or an object that two threads can write at the same time, such as an Atomic (KeptObject).  Only
//   the construction writes a T const.  No holder is the one writer of an object, so no Ref of a
//   writer can stay behind when a second holder comes.
//   The last release runs on the thread of the last holder, and the header of the shared arena
//   tells what it costs there.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/ArenaTag.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Scalar.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::core {

template <class Tag>
    requires NamedArenaTag<Tag>
class SharedArena;

// An object that some owners of a share can hold, each one on its own thread: a const object that
// two threads can read, or an object that two threads can write at the same time.  So each holder
// has the same rights, and no holder is the one writer.
template <class T>
concept KeptObject =
    RefTarget<T>
    && (std::is_const_v<T> ? ::foundation::transfer::Shareable<T> : ::foundation::transfer::Synchronized<T>);

template <KeptObject T, class Tag>
    requires NamedArenaTag<Tag>
class KeptSlot;

template <KeptObject T, class Tag, class Authority>
    requires NamedArenaTag<Tag> && std::is_class_v<Authority>
class KeptWord;

namespace detail {

class BumpArenaCore;

// The count of the shares of one shared arena.  It is the base of the block that holds the arena
// (foundation/core/SharedArena.h).
class ArenaShareCount : ::foundation::Pinned<ArenaShareCount> {
public:
    [[nodiscard]] std::uint64_t shares() const noexcept { return shares_.load_acquire(); }

    // One share more, for a holder of a share.
    CRUCIBLE_INLINE void take() noexcept { static_cast<void>(shares_.fetch_add_acq_rel(1)); }

    // Gives one share back.  The last one ends the arena and this count.
    CRUCIBLE_INLINE void release() noexcept {
        if (shares_.fetch_sub_acq_rel(1) == 1) [[unlikely]]
            end_block_();
    }

protected:
    // Only the block of a shared arena builds a count, as its base.
    ArenaShareCount() noexcept = default;
    ~ArenaShareCount() = default;

private:
    CRUCIBLE_COLD void end_block_() noexcept;

    // The count starts at the share of the writer.
    Atomic<std::uint64_t> shares_{std::uint64_t{1}};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The base of each cell of a shared arena.  It has no bytes, so it has the address of the object
// of the cell.  A word that names the base thus names the object with no offset, and the type of the
// word names no type of the object.  Only a KeptCell builds one.
class KeptBase {
public:
    KeptBase(KeptBase const&) = delete("the words of the owners name the place of the cell");

protected:
    // Both are user-provided, so no copy of bytes and no lifetime start over a buffer builds a base.
    // The byte_seal of foundation/ByteSeal.h does this too, but an object with a seal of its own could
    // then not have the address of the base.
    KeptBase() noexcept {}
    KeptBase& operator=(KeptBase const&) noexcept { return *this; }
    ~KeptBase() = default;
};

// One object of a shared arena, and behind it the address of the count of the arena.  So one word
// names the object and its arena.  The arena is the one that holds the bytes of the cell, so the
// cell is no borrow of a different owner (the mark).
template <class T>
class[[= owns_its_storage{}]] KeptCell final : public KeptBase {
public:
    template <class... Args>
        requires std::is_nothrow_constructible_v<T, Args&&...>
    explicit KeptCell(ArenaShareCount& arena, Args&&... args) noexcept
        : object_(static_cast<Args&&>(args)...), arena_{&arena} {}
    KeptCell& operator=(KeptCell const&) = delete("only the construction writes the parts of a cell");

    CRUCIBLE_INLINE void take() const noexcept { arena_->take(); }
    CRUCIBLE_INLINE void release() const noexcept { arena_->release(); }

private:
    friend class ::foundation::core::KeptRefDoor;

    T object_;
    ArenaShareCount* arena_;
};

// The cell of an object T, also of a T const.
template <class T>
using KeptCellOf = KeptCell<std::remove_const_t<T>>;

// The cell of the base.  Only the make of a shared arena builds a base, as the part of a cell, and
// the type of each word that names a base names the T of its cell too.
template <class T>
[[nodiscard]] CRUCIBLE_INLINE KeptCellOf<T>& cell_of_(KeptBase& base) noexcept {
    return static_cast<KeptCellOf<T>&>(base);
}

// The release of the share behind a base, for a list that names no type of the object.
using ReleaseOfBase = void(KeptBase& base) noexcept;
template <class T>
void release_base_(KeptBase& base) noexcept {
    cell_of_<T>(base).release();
}

// The address of a cell of a shared arena, or null: the word of a slot.  It moves between
// threads: no thread writes the address of the count after the make of the cell, the count is
// atomic, and each holder can use the object on its own thread (KeptObject).  A holder of the address
// changes the count, and no door of a holder reads it.  So no body learns there what a sibling did.
struct[[= ::foundation::transfer::sendable{}]][[= ::foundation::transfer::lends_no_wait{}]] KeptAddress final {
    KeptBase* base = nullptr;
};

// The object that a slot keeps through its word.  The word names no type of the object, and the
// rule view-escape reads the types of the members.  With this member, it finds that the end of the
// holder of the slot ends each Ref of observe.
template <class T>
struct[[= ::foundation::transfer::payload_cell{}]] KeptByWord final {};

}  // namespace detail

// The door of the names of a shared object to the door of a Ref (the doors of the owners above
// foundation/core/Ref.h).  Its one member is private, and the two classes of this header are its
// friends.  The invariant: each one lends the object behind a word whose share it holds.
class KeptRefDoor final : ::foundation::NoObject<KeptRefDoor> {
    template <KeptObject T, class Tag>
        requires NamedArenaTag<Tag>
    friend class ArenaKept;
    template <KeptObject T, class Tag>
        requires NamedArenaTag<Tag>
    friend class KeptSlot;

    template <class T, class Tag>
    [[nodiscard]] CRUCIBLE_INLINE static Ref<T, Tag> lend_(detail::KeptCellOf<T>& cell) noexcept {
        return detail::RefDoor::lend<Tag>(cell.object_);
    }
};

namespace detail::owner {

// The word of an ArenaKept: the cell of its object in a shared arena, or null when it holds none.
// Its end gives a share back, and no storage, so it names no facts.  The type of the cell names the
// object, so the rule view-escape finds that a move and an assignment of the owner end each Ref of
// the object.
template <class T>
struct ArenaKeptState {
    using owner_state_mark = OwnerStateMark;
    using facts = NoHeapStorage;

    KeptCell<T>* cell = nullptr;

    [[nodiscard]] static constexpr ArenaKeptState emptied(ArenaKeptState const& /*state*/) noexcept {
        return ArenaKeptState{};
    }
    static void release(ArenaKeptState const& state) noexcept {
        if (state.cell != nullptr) state.cell->release();
    }
};

}  // namespace detail::owner

// One share of a shared arena, with the object that it names (the life).
template <KeptObject T, class Tag>
    requires NamedArenaTag<Tag>
class [[nodiscard]][[= ::foundation::transfer::by_arguments{}]] ArenaKept final
    : public OwnerCore<detail::owner::ArenaKeptState<std::remove_const_t<T>>, ArenaKept<T, Tag>> {
    using State = detail::owner::ArenaKeptState<std::remove_const_t<T>>;
    using Core = OwnerCore<State, ArenaKept>;
    using Cell = detail::KeptCellOf<T>;
    // The sizeof completes the class of the cell here.  A body that comes before the first make reads
    // a Ref of the object too, and the rule view-escape sees no object in a class that is only named.
    static_assert(sizeof(Cell) > sizeof(detail::KeptBase));

    template <class OtherTag>
        requires NamedArenaTag<OtherTag>
    friend class SharedArena;
    friend class KeptSlot<T, Tag>;
    template <KeptObject U, class OtherTag, class Authority>
        requires NamedArenaTag<OtherTag> && std::is_class_v<Authority>
    friend class KeptWord;

    // The holder of a share that the caller took for it.
    explicit ArenaKept(Cell& cell) noexcept : Core{State{&cell}} {}

    [[nodiscard]] Cell& held_() const noexcept {
        if (this->state_.cell == nullptr) [[unlikely]] {
            fatal("an ArenaKept that holds no object: the program moved it before");
        }
        return *this->state_.cell;
    }

    // Gives the cell with its share to a word, and leaves this owner empty.
    [[nodiscard]] CRUCIBLE_INLINE Cell& give_share_() noexcept {
        State given = this->take_state_();
        if (given.cell == nullptr) [[unlikely]] {
            fatal("an ArenaKept that holds no object: the program moved it before");
        }
        return *given.cell;
    }

public:
    ArenaKept(ArenaKept&&) noexcept = default;
    ArenaKept& operator=(ArenaKept&&) noexcept = default;
    ArenaKept(ArenaKept const&) = delete("a copy would hide the step that takes a share: call another()");
    ArenaKept& operator=(ArenaKept const&) = delete("a copy would hide the step that takes a share: call another()");
    ~ArenaKept() = default;

    // The object.  The Ref holds no share.
    [[nodiscard]] Ref<T, Tag> ref(this ArenaKept const& self CRUCIBLE_LIFETIMEBOUND) noexcept {
        return KeptRefDoor::template lend_<T, Tag>(self.held_());
    }
    void ref(this ArenaKept const&& self) =
        delete("a Ref of a temporary ArenaKept names an object whose share ends with the statement");

    // One more share of the arena, with the same object.  Complexity: one atomic addition.
    [[nodiscard]] ArenaKept another() const noexcept {
        Cell& cell = held_();
        cell.take();
        return ArenaKept{cell};
    }
};

namespace detail {

template <class T>
inline constexpr bool is_kept_slot_v = false;
template <class T, class Tag>
inline constexpr bool is_kept_slot_v<KeptSlot<T, Tag>> = true;

template <class T>
[[nodiscard]] consteval std::size_t count_kept_slots_();

// The kept answer, so a unit reads the parts of a class one time.
template <class T>
inline constexpr std::size_t kept_slot_count_v = count_kept_slots_<T>();

// The slots in one part of a class.  A reference is no part of the object that it names, so it
// holds no slot.
[[nodiscard]] consteval std::size_t slots_of_part_(std::meta::info part) {
    std::meta::info const arguments[] = {std::meta::remove_cv(part)};
    return std::meta::extract<std::size_t>(std::meta::substitute(^^kept_slot_count_v, arguments));
}

// The count of the slots in an object of T, in its bases, its members and its arrays at each depth.
// Complexity: linear in the parts, one time for each class.
template <class T>
[[nodiscard]] consteval std::size_t count_kept_slots_() {
    if constexpr (is_kept_slot_v<T>) {
        return 1;
    } else if constexpr (std::is_bounded_array_v<T>) {
        return std::extent_v<T> * slots_of_part_(^^std::remove_extent_t<T>);
    } else if constexpr (std::is_class_v<T>) {
        std::size_t slots = 0;
        for (std::size_t index = 0; index < base_count(^^T); ++index)
            slots += slots_of_part_(base_type_at(^^T, index));
        for (std::size_t index = 0; index < member_count(^^T); ++index)
            slots += slots_of_part_(member_type_at(^^T, index));
        return slots;
    } else {
        return 0;
    }
}

template <class T, class Visit>
void visit_kept_slots_(T const& object, Visit& visit) noexcept;

template <std::size_t Index, class T, class IntoPart>
void visit_slots_of_base_(T const& object, IntoPart& into_part) noexcept {
    if constexpr (slots_of_part_(base_type_at(^^T, Index)) != 0) visit_base_at_<Index>(object, into_part);
}

template <std::size_t Index, class T, class IntoPart>
void visit_slots_of_member_(T const& object, IntoPart& into_part) noexcept {
    if constexpr (slots_of_part_(member_type_at(^^T, Index)) != 0) visit_field_at_<Index>(object, into_part);
}

template <class T, class Visit, std::size_t... Bases, std::size_t... Members>
void visit_slots_of_parts_(T const& object, Visit& visit, std::index_sequence<Bases...> /*bases*/,
                           std::index_sequence<Members...> /*members*/) noexcept {
    auto const into_part = [&visit](auto const& part) noexcept { visit_kept_slots_(part, visit); };
    (visit_slots_of_base_<Bases>(object, into_part), ...);
    (visit_slots_of_member_<Members>(object, into_part), ...);
}

// Calls visit with each slot that kept_slot_count_v<T> counts.  Complexity: linear in the parts that
// hold a slot.
template <class T, class Visit>
void visit_kept_slots_(T const& object, Visit& visit) noexcept {
    ::foundation::linear::lend_kept(visit);
    if constexpr (is_kept_slot_v<T>) {
        ::foundation::linear::call_lent(visit, object);
    } else if constexpr (std::is_array_v<T>) {
        for (auto const& element : object)
            visit_kept_slots_(element, visit);
    } else {
        visit_slots_of_parts_(object, visit, std::make_index_sequence<base_count(^^T)>{},
                              std::make_index_sequence<member_count(^^T)>{});
    }
}

// True when the walk of the holder comes to this very slot, so the make of the holder puts it on
// the list of its arena.  The walk reads only addresses, so the parts need no value yet.
// Complexity: linear in the slots of the holder.  The place of each part is fixed, so an inlined call
// for a member folds to true.
template <class Holder, class Slot>
[[nodiscard]] CRUCIBLE_INLINE bool is_slot_of_(Holder const& holder, Slot const& slot) noexcept {
    bool is_found = false;
    auto const compare = [&is_found, &slot]<class Object, class Tag>(KeptSlot<Object, Tag> const& part) noexcept {
        if constexpr (std::is_same_v<KeptSlot<Object, Tag>, Slot>) is_found = is_found || &part == &slot;
    };
    visit_kept_slots_(holder, compare);
    return is_found;
}

}  // namespace detail

template <class T>
concept HoldsKeptSlot = detail::kept_slot_count_v<T> != 0;

// A class whose objects only the make of an arena of the tag builds, with a slot in it: each
// constructor takes the build key of the tag (ArenaBuildKey of foundation/core/Ref.h).
template <class Holder, class Home>
concept SlotHolder = NamedArenaTag<Home> && detail::is_built_only_by_arena_v<Holder, Home> && HoldsKeptSlot<Holder>;

// The key of the constructor of a slot in an object of the holder, which an arena of the tag Home
// builds.  Only a member of the holder builds one, as with the key of the word of a Box
// (foundation/core/Ref.h).
template <class Holder, class Home>
    requires std::is_class_v<Holder> && NamedArenaTag<Home>
class [[nodiscard]] kept_slot_key {
    friend Holder;

    // Both constructors are user-provided, so no byte copy and no lifetime start over a buffer
    // builds a key.
    constexpr kept_slot_key() noexcept {}
    constexpr kept_slot_key(kept_slot_key const&) noexcept {}

public:
    kept_slot_key& operator=(kept_slot_key const&) = delete("a key of a slot lives for one constructor");
};

// A slot of one publisher that owns a share of the arena of its object (the life).  The slot is one
// atomic word, and the empty word is the state before the publish.
//
// A slot has no end of its own, so it stands only in an object that the make of an arena builds,
// where the make finds it.  The constructor takes the key of the holder and the holder:
//     explicit Node(ArenaBuildKey<Tag, Node> key) noexcept : slot{kept_slot_key<Node, Tag>{}, *this} {}
// Only a member of the holder builds the key, and only an arena of the tag builds the holder.  So a
// slot on a frame, in a run of an arena, in an epoch or in an object of a shared arena does not
// compile.  One wrong form is left: a member function of the holder that builds a slot outside of its
// object.  The constructor compares its address with the slots of the holder, and ends the process
// there.  For a member of the holder the compiler folds that test away.
template <KeptObject T, class Tag>
    requires NamedArenaTag<Tag>
class CRUCIBLE_OWNER[[= owns_its_storage{}]] KeptSlot final : ::foundation::Pinned<KeptSlot<T, Tag>> {
public:
    using brand_type = Tag;

    // The empty slot of the holder.  The constructor reads no byte of the holder.
    template <class Holder, class Home>
        requires SlotHolder<Holder, Home>
    CRUCIBLE_INLINE constexpr KeptSlot(kept_slot_key<Holder, Home> const& /*key*/, Holder const& holder) noexcept {
        if (!detail::is_slot_of_(holder, *this)) [[unlikely]] {
            fatal("a KeptSlot outside of its holder: no arena releases its share");
        }
    }
    template <class Holder, class Home>
        requires(!SlotHolder<Holder, Home>)
    KeptSlot(kept_slot_key<Holder, Home> const& key, Holder const& holder) =
        delete("only the end of an arena releases the share of a slot, so the slot is a part of the holder, and each "
               "constructor of the holder takes the build key of the arena (ArenaBuildKey of foundation/core/Ref.h)");
    KeptSlot() = delete("a slot takes its holder, which only an arena builds: "
                        "slot{kept_slot_key<Holder, Tag>{}, *this}");
    ~KeptSlot() = default;

    // Gives the share to the slot, and the end of the arena of the slot gives it back.  A second
    // publish ends the process in each build.
    CRUCIBLE_INLINE void publish(ArenaKept<T, Tag> kept) noexcept {
        if (word_.cas_acq_rel(detail::KeptAddress{}, detail::KeptAddress{&kept.give_share_()}).is_err()) [[unlikely]] {
            fatal("a second publish into a KeptSlot: one publisher fills a slot one time");
        }
    }

    // The object of the publisher, or no value before the publish.
    [[nodiscard]] CRUCIBLE_INLINE Option<Ref<T, Tag>> observe(this KeptSlot const& self
                                                              CRUCIBLE_LIFETIMEBOUND) noexcept {
        detail::KeptBase* const base = self.word_.load_acquire().base;
        if (base == nullptr) return none;
        return some(KeptRefDoor::template lend_<T, Tag>(detail::cell_of_<T>(*base)));
    }
    void observe(this KeptSlot const&& self) = delete("a Ref of a temporary slot names an object that nobody keeps");

    // One more share of the object, or no value before the publish.  The slot keeps its own share
    // while the caller takes this one.
    [[nodiscard]] Option<ArenaKept<T, Tag>> another() const noexcept {
        detail::KeptBase* const base = word_.load_acquire().base;
        if (base == nullptr) return none;
        detail::KeptCellOf<T>& cell = detail::cell_of_<T>(*base);
        cell.take();
        return some(ArenaKept<T, Tag>{cell});
    }

    [[nodiscard]] CRUCIBLE_INLINE bool is_published() const noexcept { return word_.load_acquire().base != nullptr; }

private:
    friend class detail::BumpArenaCore;
    template <KeptObject U, class OtherTag, class Authority>
        requires NamedArenaTag<OtherTag> && std::is_class_v<Authority>
    friend class KeptWord;

    // The slot of a KeptWord, whose end releases the share.
    struct EndsWithWord final {};
    constexpr explicit KeptSlot(EndsWithWord /*holder*/) noexcept {}

    Atomic<detail::KeptAddress> word_{};
    [[no_unique_address]] detail::KeptByWord<T> object_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

}  // namespace foundation::core
