#pragma once

// The marked link of a slot that two threads share, and the wait door of one
// posted link (post_and_wait).
//
// MarkedLink<T, Mark>
//   One word that holds one of three states: empty, a link of an object of T,
//   or one mark of the scoped enum Mark.  The empty word is zero.  The mark
//   whose value is k is the word k + 1.  A link is the address of its object.
//   The address of an object of T is a multiple of alignof(T), and each mark
//   word is below alignof(T), so no address equals a mark word.  So the word
//   shares no bit of an address with a mark, and the constraint
//   MarkedLinkTarget states that the marks fit below the alignment.  The
//   enumerators of Mark hold the values 0 to N - 1.  NoMark has no
//   enumerator, so a slot of NoMark holds a link or no value.
//
//   The value is its word, and nothing else, so the base Atomic holds it as
//   its own bits: Atomic<MarkedLink<T, Mark>> loads, stores and compares one
//   word.  match gives the state to one of three arms.  The link arm takes a
//   Ref of T const, on the brand that T states as its brand_type, so a slot
//   takes no link of an object of a different kind.  The Ref comes from the
//   word through MarkedLinkRefDoor, the one door of Ref.h that this header
//   defines.
//
//   The word is a number, so no walk of the types sees a borrow in a link.  So
//   only post_and_wait makes a link of an object: its frame holds the object
//   until the slot gave the link back.  Each other caller makes the empty word
//   and the marks.
//
// post_and_wait
//   A thread posts a link of an object of its frame into a slot that a reader
//   thread reads, and it waits until the reader is done with the object.  The
//   link names an object that ends with the frame of the poster, so the door
//   holds the whole lend: it stores the link, calls the wait body one time,
//   and reads the slot at its end.  The reader takes the link from the slot,
//   and it clears the slot before it signals the end that the wait body waits
//   for.  When the slot still names the posted object at the end of the door,
//   the door ends the process.  The end of the lend is a fact of the other
//   thread, so no type carries it: the door checks it one time, at the
//   boundary of the two threads.
//
//   The part that no check sees: the reader must not use the link after it
//   signals the end.  The poster then returns, and its frame ends the object.
//   A copy of the link that the reader keeps past its signal names a dead
//   object, and a match of that copy reads dead memory.  The end check reads the
//   slot, and no copy of the link.  A slot class that matches its link in place
//   and never gives it away as a value would close this.
//
//   The rule view-escape reads a call of the door as no store of the posted
//   object: the slot keeps a word, and the posted object comes in at T
//   const&, so the class of the slot does not keep the class of the object
//   (the stores into a holder of utils/tools/quarantine/escape.cpp).  So the
//   parameter of the posted object takes no lifetime mark: the mark states a
//   store that outlives the call, and this store ends in the call.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Ref.h>
#include <foundation/reflect/EnumName.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core {

// The mark type of a slot that holds a link or no value.
enum class NoMark : std::uint8_t {
};

// The target and the marks of a marked link: T states its brand, Mark is a
// scoped enum whose enumerators hold the values 0 to N - 1 (DenseEnum of
// foundation/reflect/EnumName.h), and the N mark words 1 to N are below the
// alignment of T, so no address of an object of T equals a mark word.  The brand
// is one of the object itself (BrandStatement of foundation/core/Ref.h).  A link
// names an object of the frame of its poster, so a Ref of it with the brand of an
// arena would tell a false place, and an arena would keep that Ref.  A Ref with the
// brand of static storage would tell that the object never ends, and a static would
// keep that Ref.  The last clause does not replace the clause before it:
// BrandStatement::of_object is also the statement of a class that only an arena of
// its tag builds.
template <class T, class Mark>
concept MarkedLinkTarget =
    ::foundation::brand::IsBranded<T> && std::is_object_v<T> && ::foundation::reflect::DenseEnum<Mark>
    && ::foundation::reflect::enum_count<Mark> < alignof(T)
    && detail::arena_brand_kind_(^^::foundation::brand::brand_of_t<T>) == detail::ArenaBrandKind::none
    && detail::brand_statement_v<std::remove_cv_t<T>> == detail::BrandStatement::of_object;

template <class T, class Mark>
    requires MarkedLinkTarget<T, Mark>
class MarkedLink;

// A wait body of post_and_wait: the door calls it with no argument and no
// throw, and it passes the gates of a frame body (FrameGates of
// foundation/core/DoorGates.h): it holds no linear value, and it stores no
// borrow outside the frame.
template <class Wait>
concept PostWait = ::foundation::linear::LentNothrowCall<Wait&> && ::foundation::core::FrameGates<Wait>;

// The state of a slot that takes a post: none for the empty word, or a mark.  A slot with a link is
// no such state, so no caller can ask for a post over an object that the reader did not take.  The
// slot gives the type of the marks, and this argument does not.
template <class Mark>
using FreeSlot = std::type_identity_t<::foundation::core::Option<Mark>>;

// The one maker of a link of an object (the definition below).  MarkedLink
// names it as a friend, so this declaration stands before the class.
template <class T, class Mark, class Wait>
    requires PostWait<Wait>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::CasRefusal<MarkedLink<T, Mark>>>
post_and_wait(::foundation::core::Atomic<MarkedLink<T, Mark>>& slot, FreeSlot<Mark> expected, T const& posted,
              Wait&& wait) noexcept;

// The door of a marked link to the door of a Ref: RefDoor befriends it, and
// its one definition lends the object of the word of a link only to
// MarkedLink.  A home owner row of utils/rule-table.txt keeps this definition
// in this header.
class MarkedLinkRefDoor final : ::foundation::NoObject<MarkedLinkRefDoor> {
    template <class T, class Mark>
        requires MarkedLinkTarget<T, Mark>
    friend class MarkedLink;

    // The object of a word that of() stored, as a Ref of the brand of T.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

template <class T, class Mark>
    requires MarkedLinkTarget<T, Mark>
class MarkedLink final {
public:
    // The Ref of the link arm of match.
    using LinkRef = ::foundation::core::Ref<T const, ::foundation::brand::brand_of_t<T>>;
    // The links that a slot holds at one time, for a proof of a wait (foundation/alloc/PlaceFacts.h).
    // Only post_and_wait makes a link, and the type of its expected state has no link (FreeSlot).  So a
    // poster waits until the reader took the link before.
    static constexpr std::size_t sure_room = 1;

    // The empty word.
    constexpr MarkedLink() noexcept = default;

    // The word of the mark.  Complexity: O(1).
    [[nodiscard]] static constexpr MarkedLink mark(Mark marked) noexcept {
        return MarkedLink{static_cast<std::uintptr_t>(static_cast<std::underlying_type_t<Mark>>(marked)) + 1};
    }

    [[nodiscard]] constexpr bool is_empty() const noexcept { return word_ == 0; }

    // True when the word is the link of object.  Complexity: O(1).
    [[nodiscard]] bool names(T const& object) const noexcept {
        return word_ == __builtin_bit_cast(std::uintptr_t, __builtin_addressof(object));
    }

    // The result of on_empty for the empty word, of on_link for a link, with
    // the Ref of its object, or of on_mark for a mark, with the mark.  The
    // three arms give one type, and that type borrows only from calls
    // (BorrowsOnlyFromCalls of foundation/core/Choice.h).  The Ref has no brand
    // of a call (MarkedLinkTarget), so it is no such borrow.  The linked object can
    // end after the match, as the posted object of post_and_wait ends with
    // the frame of its poster, so no Ref of it leaves the match.
    // Complexity: two compares and one arm.
    template <class OnEmpty, class OnLink, class OnMark>
        requires ::foundation::linear::LentNothrowCall<OnEmpty&&>
              && ::foundation::linear::LentNothrowCall<OnLink&&, LinkRef>
              && ::foundation::linear::LentNothrowCall<OnMark&&, Mark>
              && std::same_as<::foundation::linear::lent_result_t<OnEmpty&&>,
                              ::foundation::linear::lent_result_t<OnLink&&, LinkRef>>
              && std::same_as<::foundation::linear::lent_result_t<OnEmpty&&>,
                              ::foundation::linear::lent_result_t<OnMark&&, Mark>>
              && ::foundation::core::BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<OnEmpty&&>>
              && ::foundation::linear::HoldsNoLinearValue<OnEmpty> && ::foundation::linear::HoldsNoLinearValue<OnLink>
              && ::foundation::linear::HoldsNoLinearValue<OnMark>
    [[gnu::always_inline]] ::foundation::linear::lent_result_t<OnEmpty&&> match(OnEmpty&& on_empty, OnLink&& on_link,
                                                                                OnMark&& on_mark) const noexcept {
        if (word_ == 0) return ::foundation::linear::call_lent(static_cast<OnEmpty&&>(on_empty));
        if (word_ <= kMarkCount) {
            Mark const marked = static_cast<Mark>(static_cast<std::underlying_type_t<Mark>>(word_ - 1));
            return ::foundation::linear::call_lent(static_cast<OnMark&&>(on_mark), marked);
        }
        T const& object = *__builtin_bit_cast(T const*, word_);
        return ::foundation::linear::call_lent(
            static_cast<OnLink&&>(on_link),
            ::foundation::core::MarkedLinkRefDoor::lend_<::foundation::brand::brand_of_t<T>>(object));
    }

    // The word of an Atomic cell of links (foundation/core/Atomic.h).  Only a cell makes a link of a
    // word, and a cell holds only words that a link gave.
    using atomic_word_type = std::uintptr_t;
    [[nodiscard]] constexpr std::uintptr_t to_atomic_word() const noexcept { return word_; }
    [[nodiscard]] static constexpr MarkedLink
    from_atomic_word(::foundation::core::atomic_word_key<MarkedLink> const& /*key*/, std::uintptr_t word) noexcept {
        return MarkedLink{word};
    }

    // The byte_seal member has no ==, so the == cannot be defaulted.
    [[nodiscard]] friend constexpr bool operator==(MarkedLink const& left, MarkedLink const& right) noexcept {
        return left.word_ == right.word_;
    }

private:
    template <class U, class M, class Wait>
        requires PostWait<Wait>
    friend ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::CasRefusal<MarkedLink<U, M>>>
    post_and_wait(::foundation::core::Atomic<MarkedLink<U, M>>& slot, FreeSlot<M> expected, U const& posted,
                  Wait&& wait) noexcept;

    static constexpr std::uintptr_t kMarkCount = ::foundation::reflect::enum_count<Mark>;

    constexpr explicit MarkedLink(std::uintptr_t word) noexcept : word_{word} {}

    // The link of the object that post_and_wait lends: the address of the object
    // is the word.  Complexity: O(1).
    [[nodiscard]] static MarkedLink of_(T const& object) noexcept {
        return MarkedLink{__builtin_bit_cast(std::uintptr_t, __builtin_addressof(object))};
    }

    std::uintptr_t word_ = 0;
    // The word can name an object, so no copy of bytes builds a link.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

namespace detail {

// The fatal exit of a door whose slot still names the posted object after the
// wait body returned.
[[noreturn]] CRUCIBLE_COLD inline void refuse_held_link_() noexcept {
    ::foundation::core::fatal(
        "post_and_wait: the slot still names the posted object after the wait: the reader must take the link and "
        "clear the slot before it signals the end");
}

}  // namespace detail

// Stores the link of posted into slot when slot holds expected, which is the
// empty word or a mark and never a link, calls wait one
// time, and gives Unit.  A refused compare stores nothing, calls no wait, and
// gives the refusal with the value that slot held.  After the wait, the door
// reads slot with acquire order, and it ends the process when slot still names
// posted.  Complexity: one compare-and-swap, one call of wait, and one load.
template <class T, class Mark, class Wait>
    requires PostWait<Wait>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::CasRefusal<MarkedLink<T, Mark>>>
post_and_wait(::foundation::core::Atomic<MarkedLink<T, Mark>>& slot, FreeSlot<Mark> expected, T const& posted,
              Wait&& wait) noexcept {
    MarkedLink<T, Mark> const free_word =
        expected.match([](Mark marked) noexcept { return MarkedLink<T, Mark>::mark(marked); },
                       []() noexcept { return MarkedLink<T, Mark>{}; });
    auto stored = slot.cas_acq_rel(free_word, MarkedLink<T, Mark>::of_(posted));
    if (stored.is_err()) {
        return stored;
    }
    ::foundation::linear::call_lent(wait);
    if (slot.load_acquire().names(posted)) [[unlikely]] {
        detail::refuse_held_link_();
    }
    return stored;
}

// A posted temporary ends at the end of the full expression, before the
// reader takes the link.
template <class T, class Mark, class Wait>
void post_and_wait(::foundation::core::Atomic<MarkedLink<T, Mark>>& slot, FreeSlot<Mark> expected, T const&& posted,
                   Wait&& wait) = delete("a posted link of a temporary names an object that ends at "
                                         "the end of the full expression: post an object of the "
                                         "frame of the caller");

// A word that a caller read from the slot can be the link of another poster, and a
// post over it would replace an object that the reader did not take.
template <class T, class Mark, class Wait>
void post_and_wait(::foundation::core::Atomic<MarkedLink<T, Mark>>& slot, MarkedLink<T, Mark> expected, T const& posted,
                   Wait&& wait) = delete("the expected word of a post can be the link of another poster, whose object "
                                         "the reader did not take: name the free state, which is none for the empty "
                                         "slot, or a mark");

}  // namespace foundation::core
