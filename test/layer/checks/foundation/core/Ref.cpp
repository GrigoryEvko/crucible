// The compile-time checks of foundation/core/Ref.h.

#include <foundation/core/Ref.h>

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/core/Text.h>
#include <foundation/core/Verbs.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::ref_checks {

struct NoMarker {};

struct Abstract {
    virtual ~Abstract() = default;
    virtual void act() = 0;
};

struct OverAligned {
    alignas(128) int value = 0;
};

// One pointer, and nothing more.
static_assert(sizeof(Box<int>) == sizeof(void*));
static_assert(sizeof(Box<OverAligned>) == sizeof(void*));

// Move-only, and the move does not throw.
static_assert(!std::is_copy_constructible_v<Box<int>>);
static_assert(!std::is_copy_assignable_v<Box<int>>);
static_assert(std::is_nothrow_move_constructible_v<Box<int>>);
static_assert(std::is_nothrow_move_assignable_v<Box<int>>);
static_assert(!std::is_trivially_copyable_v<Box<int>>);
static_assert(!std::is_default_constructible_v<Box<int>>);

// A Box of a linear payload is linear, and it has no move assignment, so the
// rule must-consume refuses its drop.  A Box of a plain payload is not
// linear.  A Hole is linear.
static_assert(::foundation::linear::is_linear_v<Box<Hole<8, 8>>> && !std::is_move_assignable_v<Box<Hole<8, 8>>>);
static_assert(std::is_nothrow_move_constructible_v<Box<Hole<8, 8>>>);
static_assert(!::foundation::linear::is_linear_v<Box<int>> && !::foundation::linear::is_linear_v<Box<OverAligned>>);
static_assert(!DroppableBoxPayload<Hole<8, 8>> && DroppableBoxPayload<int>);

// An Option of a Box holds the Box alone: the emptied state, with no object,
// is the empty value of the Option (the emptied niche of
// foundation/core/Owner.h).  The end of the object can run code, because the
// core empties the Box before the object ends.  An Option of a Box of a type
// that is only declared, such as the next node of a list, has the same form.
// A Box of a linear payload takes the owning form, whose flag ends the process
// at the end of a full Option.
struct EndsWithCode {
    std::uint64_t word = 0;
    ~EndsWithCode() { word = 0; }
};
struct ListNode {
    Option<Box<ListNode>> next{none};
};
static_assert(EndRunsCode<Box<EndsWithCode>> && !EndRunsCode<Box<int>>);
static_assert(detail::option_form_of<Box<int>> == detail::OptionForm::emptied);
static_assert(detail::option_form_of<Box<EndsWithCode>> == detail::OptionForm::emptied);
static_assert(sizeof(Option<Box<int>>) == sizeof(void*) && sizeof(Option<Box<OverAligned>>) == sizeof(void*));
static_assert(sizeof(Option<Box<EndsWithCode>>) == sizeof(void*));
static_assert(sizeof(ListNode) == sizeof(void*));
static_assert(detail::option_form_of<Box<Hole<8, 8>>> == detail::OptionForm::owning);
// Only the reader of the niche builds the key of the empty Box.
static_assert(!std::is_default_constructible_v<emptied_key<Box<int>>>);

// The read doors of a Box test no address for an object in the null page of
// foundation/Platform.h, whose read through the address zero faults.  An
// object of more bytes and an object with no byte keep the test.
struct EmptyObject {};
struct PageObject {
    FixedArray<unsigned char, ::foundation::null_page_bytes> bytes{};
};
struct LargerObject {
    FixedArray<unsigned char, ::foundation::null_page_bytes + 1> bytes{};
};
static_assert(detail::reads_fault_at_null<int> && detail::reads_fault_at_null<EndsWithCode>);
static_assert(detail::reads_fault_at_null<PageObject> && !detail::reads_fault_at_null<LargerObject>);
static_assert(!detail::reads_fault_at_null<EmptyObject>);

// No pointer converts to a Box.
static_assert(!std::is_constructible_v<Box<int>, int*>);
static_assert(!std::is_convertible_v<int*, Box<int>>);

// The constructor of a Box takes the key, and only BoxDoor builds a key.
// The key is not trivially copyable, so std::bit_cast builds no key either.
static_assert(!std::is_constructible_v<Box<int>, int>);
static_assert(!std::is_default_constructible_v<detail::BoxKey>);
static_assert(!std::is_copy_constructible_v<detail::BoxKey>);
static_assert(!std::is_copy_assignable_v<detail::BoxKey>);
static_assert(!std::is_trivially_copyable_v<detail::BoxKey>);

// The word of a Box is one pointer, and it is linear: it has no copy and no
// assignment, its move does not throw, and std::bit_cast builds no word.
// Only a member of the authority builds its key, and no byte copy builds
// one.  A word of one authority is no word of another, and only a Box and
// the open of a cell build a word that holds an object.  The fixtures
// neg_core_box_word_copy_claimed_two_times and
// neg_core_box_word_copy_into_borrow_body show the refusal of a copy.
struct WordAuthority {};
struct OtherAuthority {};
static_assert(sizeof(BoxWord<int, WordAuthority>) == sizeof(void*));
static_assert(::foundation::linear::is_linear_v<BoxWord<int, WordAuthority>>);
static_assert(!std::is_trivially_copyable_v<BoxWord<int, WordAuthority>>);
static_assert(!std::is_copy_constructible_v<BoxWord<int, WordAuthority>>);
static_assert(!std::is_copy_assignable_v<BoxWord<int, WordAuthority>>);
static_assert(!std::is_move_assignable_v<BoxWord<int, WordAuthority>>);
static_assert(std::is_nothrow_move_constructible_v<BoxWord<int, WordAuthority>>);
static_assert(std::is_nothrow_default_constructible_v<BoxWord<int, WordAuthority>>);
static_assert(!std::is_constructible_v<BoxWord<int, WordAuthority>, int*>);
static_assert(!std::is_same_v<BoxWord<int, WordAuthority>, BoxWord<int, OtherAuthority>>);
static_assert(!std::is_default_constructible_v<box_word_key<WordAuthority>>);
static_assert(!std::is_copy_constructible_v<box_word_key<WordAuthority>>);
static_assert(!std::is_copy_assignable_v<box_word_key<WordAuthority>>);
static_assert(!std::is_trivially_copyable_v<box_word_key<WordAuthority>>);
static_assert(!std::is_constructible_v<Box<int>, BoxWord<int, WordAuthority>>);
static_assert(!std::is_constructible_v<Box<int>, BoxWord<int, WordAuthority>, box_word_key<OtherAuthority> const&>);

// The borrow of a word takes the key of its own authority and a body, and it
// lends the object only to a body whose result holds no borrow.  A borrow
// with no body is deleted, because it would give a Ref out of the call.  The
// fixtures neg_core_box_word_borrow_with_no_key,
// neg_core_box_word_borrow_by_another_authority and
// neg_core_box_word_ref_after_claim show the refusals with their diagnostics.
struct ReadsWordObject {
    int operator()(int& object) const noexcept { return object; }
};
struct KeepsWordObject {
    int& operator()(int& object) const noexcept { return object; }
};
template <class Word, class Key, class Body>
concept BorrowsWith = requires(Word const& word, Key const& key, Body body) { word.borrow(key, body); };
template <class Word, class Key>
concept BorrowsWithNoBody = requires(Word const& word, Key const& key) { word.borrow(key); };
template <class Word, class Body>
concept BorrowsWithNoKey = requires(Word const& word, Body body) { word.borrow(body); };
static_assert(BorrowsWith<BoxWord<int, WordAuthority>, box_word_key<WordAuthority>, ReadsWordObject>);
static_assert(!BorrowsWith<BoxWord<int, WordAuthority>, box_word_key<OtherAuthority>, ReadsWordObject>);
static_assert(!BorrowsWith<BoxWord<int, WordAuthority>, box_word_key<WordAuthority>, KeepsWordObject>);
static_assert(!BorrowsWithNoBody<BoxWord<int, WordAuthority>, box_word_key<WordAuthority>>);
static_assert(!BorrowsWithNoKey<BoxWord<int, WordAuthority>, ReadsWordObject>);

// The Box of a claim takes the word that the authority gives up, with the key
// of its own authority, so the claim leaves the word that it takes empty.  A
// named word and a const word build no Box.  The fixture
// neg_core_box_word_second_claim shows the refusal of claim_box with its
// diagnostic.
static_assert(std::is_constructible_v<Box<int>, BoxWord<int, WordAuthority>, box_word_key<WordAuthority> const&>);
static_assert(!std::is_constructible_v<Box<int>, BoxWord<int, WordAuthority>&, box_word_key<WordAuthority> const&>);
static_assert(
    !std::is_constructible_v<Box<int>, BoxWord<int, WordAuthority> const&, box_word_key<WordAuthority> const&>);

// The cell of a word is one pointer that a ring cell copies: trivially
// copyable and trivially destructible, as RingValue of
// fixy/concurrent/RingValue.h asks.  No address and no word converts to a
// cell, a cell of one authority is no cell of another, and no cell builds a
// Box.  The cell moves between threads as the word does.
static_assert(sizeof(BoxCell<int, WordAuthority>) == sizeof(void*));
static_assert(std::is_trivially_copyable_v<BoxCell<int, WordAuthority>>);
static_assert(std::is_trivially_destructible_v<BoxCell<int, WordAuthority>>);
static_assert(std::is_nothrow_default_constructible_v<BoxCell<int, WordAuthority>>);
static_assert(!std::is_constructible_v<BoxCell<int, WordAuthority>, int*>);
static_assert(!std::is_constructible_v<BoxCell<int, WordAuthority>, BoxWord<int, WordAuthority>>);
static_assert(!std::is_constructible_v<BoxWord<int, WordAuthority>, BoxCell<int, WordAuthority>>);
static_assert(!std::is_same_v<BoxCell<int, WordAuthority>, BoxCell<int, OtherAuthority>>);
static_assert(!std::is_constructible_v<Box<int>, BoxCell<int, WordAuthority>, box_word_key<WordAuthority> const&>);
static_assert(::foundation::transfer::Sendable<BoxCell<int, WordAuthority>>
              && ::foundation::transfer::SendableOwned<BoxCell<int, WordAuthority>>);

// seal takes the word that the authority gives up, and open takes the cell
// that the authority gives up, each with the key of its own authority.  A
// named or const word seals no cell, and a named or const cell opens no
// word, because the door leaves the value that it takes empty.
template <class Value, class Key>
concept SealsWith = requires(Value&& value, Key const& key) { static_cast<Value&&>(value).seal(key); };
template <class Value, class Key>
concept OpensWith = requires(Value&& value, Key const& key) { static_cast<Value&&>(value).open(key); };
static_assert(SealsWith<BoxWord<int, WordAuthority>, box_word_key<WordAuthority>>);
static_assert(!SealsWith<BoxWord<int, WordAuthority>&, box_word_key<WordAuthority>>);
static_assert(!SealsWith<BoxWord<int, WordAuthority> const, box_word_key<WordAuthority>>);
static_assert(!SealsWith<BoxWord<int, WordAuthority>, box_word_key<OtherAuthority>>);
static_assert(OpensWith<BoxCell<int, WordAuthority>, box_word_key<WordAuthority>>);
static_assert(!OpensWith<BoxCell<int, WordAuthority>&, box_word_key<WordAuthority>>);
static_assert(!OpensWith<BoxCell<int, WordAuthority> const, box_word_key<WordAuthority>>);
static_assert(!OpensWith<BoxCell<int, WordAuthority>, box_word_key<OtherAuthority>>);

// The hatch of the borrow is a door of the cell, which a table keeps in a
// slot, and no door of the word.  It gives a Ref out of the call with the key
// of its own authority and the key of a grant of the hatch, and no other key.
// A call with no key, or with the key of the authority alone, is deleted.
template <class Value, class Key>
concept BorrowsUncheckedWith = requires(Value const& value, Key const& key, BoxCellUncheckedBorrowKey const& grant) {
    value.borrow_unchecked(key, grant);
};
template <class Value, class Key>
concept BorrowsUncheckedWithNoGrant = requires(Value const& value, Key const& key) { value.borrow_unchecked(key); };
template <class Value>
concept BorrowsUncheckedWithNoKey = requires(Value const& value) { value.borrow_unchecked(); };
static_assert(BorrowsUncheckedWith<BoxCell<int, WordAuthority>, box_word_key<WordAuthority>>);
static_assert(!BorrowsUncheckedWith<BoxCell<int, WordAuthority>, box_word_key<OtherAuthority>>);
static_assert(!BorrowsUncheckedWithNoGrant<BoxCell<int, WordAuthority>, box_word_key<WordAuthority>>);
static_assert(!BorrowsUncheckedWithNoKey<BoxCell<int, WordAuthority>>);
static_assert(!BorrowsUncheckedWith<BoxWord<int, WordAuthority>, box_word_key<WordAuthority>>);

// Only a grant makes the key of the hatch: it has no public constructor, and
// it does not copy.
static_assert(!std::is_default_constructible_v<BoxCellUncheckedBorrowKey>);
static_assert(!std::is_copy_constructible_v<BoxCellUncheckedBorrowKey>);
static_assert(!std::is_copy_assignable_v<BoxCellUncheckedBorrowKey>);

// The payload gate.
static_assert(BoxPayload<int>);
static_assert(BoxPayload<OverAligned>);
static_assert(!BoxPayload<int[4]>);
static_assert(!BoxPayload<int const>);
static_assert(!BoxPayload<int&>);
static_assert(!BoxPayload<void>);

// A Box of a type that is only declared is a type of one pointer.  The
// mint and the end of the object need the complete type, so no unit makes
// or ends the object of such a Box.  An abstract class is a Box type that no
// mint makes.
struct OnlyDeclared;
static_assert(BoxPayload<OnlyDeclared>);
static_assert(sizeof(Box<OnlyDeclared>) == sizeof(void*));
static_assert(!CompleteBoxPayload<OnlyDeclared>);
static_assert(BoxPayload<Abstract>);
static_assert(!CompleteBoxPayload<Abstract>);
static_assert(CompleteBoxPayload<int>);
static_assert(CompleteBoxPayload<OverAligned>);

// The gate of the mint.
static_assert(CanMintBox<int, Alloc>);
static_assert(CanMintBox<int, Alloc, int>);
static_assert(!CanMintBox<int, NoMarker, int>);
static_assert(!CanMintBox<int, Alloc, char const*>);
static_assert(!CanMintBox<int[2], Alloc>);
static_assert(!CanMintBox<OnlyDeclared, Alloc>);
static_assert(!CanMintBox<Abstract, Alloc>);

// ── Ref ────────────────────────────────────────────────────────────────

// Two brands of the checks.  A brand is an empty class (foundation/Brand.h).
struct CheckBrand {};
struct OtherBrand {};

// One pointer, and an Option of a Ref has no flag.
static_assert(sizeof(Ref<int, CheckBrand>) == sizeof(void*));
static_assert(sizeof(Ref<OverAligned const, CheckBrand>) == sizeof(void*));
static_assert(sizeof(Option<Ref<int, CheckBrand>>) == sizeof(void*));
static_assert(sizeof(Option<Ref<Abstract, CheckBrand>>) == sizeof(void*));

// The niche of a Ref states that no door builds the null pointer, and the
// statement passes the three checks of the statement of
// foundation/core/Choice.h: the constructor from a reference takes the key,
// and the widening constructor takes a Ref, a stated payload, or NoWidening,
// which no code builds.  The constructor from the tag of the null value is
// private, so the walk does not judge it, and no caller builds a Ref from
// the tag.  The members of Ref read the object and write no Ref, and the
// statement stands in this header.
static_assert(detail::BuildsNoEmptyValue<Ref<int, CheckBrand>>
              && detail::BuildsNoEmptyValue<Ref<int const, CheckBrand>>);
static_assert(!std::is_constructible_v<Ref<int, CheckBrand>, detail::RefNullTag>
              && std::is_default_constructible_v<detail::RefNullTag>);
static_assert(detail::BuildsNoEmptyValue<Ref<Abstract, CheckBrand>>);
static_assert(detail::WritesNoEmptyValue<Ref<int, CheckBrand>> && detail::StatedInBase<Ref<int, CheckBrand>>);
static_assert(Ref<int, CheckBrand>::is_niche_empty_never_built.is_in_base());
static_assert(detail::CheckedStatement<Ref<Abstract, CheckBrand>>
              && detail::CheckedStatement<Ref<OverAligned const, CheckBrand>>);

// The brand changes no part of a Ref (second_brand_changes_no_part of
// foundation/core/TypeWalk.h).  A Ref of each kind of brand has one list of
// public members, each with one name, one kind and one count of parameters,
// and one count of held parts: its data members, as the kept parts of
// foundation/core/TypeParts.h read them.  The kinds are a named brand, the key
// brand of the engine, a fresh brand and a scope brand.
[[nodiscard]] consteval std::size_t member_count(std::meta::info type) {
    std::size_t count = 0;
    static_cast<void>(::foundation::reflect::find_member(type, std::meta::access_context::unprivileged(),
                                                         [&count](std::meta::info) consteval {
                                                             ++count;
                                                             return false;
                                                         }));
    return count;
}
[[nodiscard]] consteval std::meta::info member_at(std::meta::info type, std::size_t index) {
    std::size_t place = 0;
    return ::foundation::reflect::find_member(type, std::meta::access_context::unprivileged(),
                                              [&place, index](std::meta::info) consteval { return place++ == index; });
}
[[nodiscard]] consteval std::size_t parameter_count(std::meta::info function) {
    std::size_t count = 0;
    static_cast<void>(::foundation::reflect::find_parameter(function, [&count](std::meta::info) consteval {
        ++count;
        return false;
    }));
    return count;
}
[[nodiscard]] consteval bool has_one_shape(std::meta::info first, std::meta::info second) {
    if (std::meta::has_identifier(first) != std::meta::has_identifier(second)) return false;
    if (std::meta::has_identifier(first)
        && !::foundation::reflect::has_identifier_named(second, std::meta::identifier_of(first))) {
        return false;
    }
    bool const is_function = std::meta::is_function(first);
    if (is_function != std::meta::is_function(second) || std::meta::is_type(first) != std::meta::is_type(second)) {
        return false;
    }
    if (std::meta::is_nonstatic_data_member(first) != std::meta::is_nonstatic_data_member(second)
        || std::meta::is_function_template(first) != std::meta::is_function_template(second)) {
        return false;
    }
    if (!is_function) return true;
    return std::meta::is_constructor(first) == std::meta::is_constructor(second)
        && std::meta::is_special_member_function(first) == std::meta::is_special_member_function(second)
        && std::meta::is_static_member(first) == std::meta::is_static_member(second)
        && std::meta::is_deleted(first) == std::meta::is_deleted(second)
        && std::meta::is_const(first) == std::meta::is_const(second)
        && parameter_count(first) == parameter_count(second);
}
[[nodiscard]] consteval bool has_one_member_list(std::meta::info first, std::meta::info second) {
    std::size_t const held = std::meta::extract<detail::TypeParts const&>(detail::kept_held_parts_of(first)).size;
    if (std::meta::extract<detail::TypeParts const&>(detail::kept_held_parts_of(second)).size != held) return false;
    std::size_t const count = member_count(first);
    if (member_count(second) != count) return false;
    for (std::size_t index = 0; index < count; ++index) {
        if (!has_one_shape(member_at(first, index), member_at(second, index))) return false;
    }
    return true;
}
template <class Target>
[[nodiscard]] consteval bool has_one_member_list_for_each_brand() {
    using Fresh = CRUCIBLE_FRESH_BRAND;
    using Scope = CRUCIBLE_SCOPE_BRAND;
    std::meta::info const named = ^^Ref<Target, CheckBrand>;
    return has_one_member_list(named, ^^Ref<Target, detail::KeptVerdictBrand>)
        && has_one_member_list(named, ^^Ref<Target, Fresh>) && has_one_member_list(named, ^^Ref<Target, Scope>);
}
static_assert(has_one_member_list_for_each_brand<int>() && has_one_member_list_for_each_brand<int const>());
static_assert(has_one_member_list_for_each_brand<Abstract>());
static_assert(::foundation::reflect::carries_annotation(^^Ref<int, CheckBrand>,
                                                        ^^detail::second_brand_changes_no_part));

// The widening adds a const and keeps the brand.  It removes no const, it
// changes no brand, and it takes no Ref of a different target.
static_assert(std::is_nothrow_convertible_v<Ref<int, CheckBrand>, Ref<int const, CheckBrand>>);
static_assert(!std::is_constructible_v<Ref<int, CheckBrand>, Ref<int const, CheckBrand>>);
static_assert(!std::is_constructible_v<Ref<int const, CheckBrand>, Ref<int, OtherBrand>>);
static_assert(!std::is_constructible_v<Ref<long const, CheckBrand>, Ref<int, CheckBrand>>);
static_assert(!std::is_constructible_v<Ref<int, CheckBrand>, detail::NoWidening>);
static_assert(!std::is_default_constructible_v<detail::NoWidening>);
static_assert(!std::is_copy_constructible_v<detail::NoWidening>);
static_assert(!std::is_trivially_copyable_v<detail::NoWidening>);

// The statement gives an Option of a Ref the frame door that writes the Ref
// in place, for a Ref whose brand no body can make: a loan of static storage.  A
// body can make a Ref with a brand that a class states, so an Option of it has
// no frame door (LentElement of foundation/core/CaptureStore.h).
template <class O>
concept WritesRefInPlace = requires(O& option) { option.with_mut([](auto) noexcept {}, [] noexcept {}); };
static_assert(WritesRefInPlace<Option<Ref<int const, StaticStorageBrand>>>);
static_assert(!WritesRefInPlace<Option<Ref<int, CheckBrand>>>);

// The word protocol of a Ref states that only the null Ref of the niche gives
// the empty word (the word of a stated payload of foundation/core/Atomic.h),
// so the store of a full Option of a Ref tests no word.
static_assert(detail::word_statement_of(^^Ref<int, CheckBrand>) == detail::WordStatement::holds);
static_assert(AtomicValue<Option<Ref<int, CheckBrand>>>);

// A Ref copies as a pointer copies, and the seal makes it not trivially
// copyable, so std::bit_cast builds no Ref from the bytes of an address.
static_assert(std::is_trivially_copy_constructible_v<Ref<int, CheckBrand>>);
static_assert(std::is_trivially_move_constructible_v<Ref<int, CheckBrand>>);
static_assert(std::is_trivially_destructible_v<Ref<int, CheckBrand>>);
static_assert(std::is_copy_assignable_v<Ref<int, CheckBrand>>);
static_assert(!std::is_trivially_copyable_v<Ref<int, CheckBrand>>);

// No empty Ref, and no Ref from a pointer.
static_assert(!std::is_default_constructible_v<Ref<int, CheckBrand>>);
static_assert(!std::is_constructible_v<Ref<int, CheckBrand>, int*>);
static_assert(!std::is_constructible_v<Ref<int, CheckBrand>, std::nullptr_t>);

// A Ref of an object takes the key, and only RefDoor builds a key.  The key
// is not trivially copyable, so std::bit_cast builds no key either.
static_assert(!std::is_constructible_v<Ref<int, CheckBrand>, int&>);
static_assert(!std::is_default_constructible_v<detail::RefKey>);
static_assert(!std::is_copy_constructible_v<detail::RefKey>);
static_assert(!std::is_copy_assignable_v<detail::RefKey>);
static_assert(!std::is_trivially_copyable_v<detail::RefKey>);
// The key states the mark of a key of the base, so it vouches for the
// reference beside it in the walk of the constructors.
static_assert(detail::is_base_key(^^detail::RefKey) && detail::is_voucher_type(^^detail::RefKey));

// The door of a Ref is private to the friends that prove each object and each
// brand, so this unit reaches no lend with a brand that it names.  The same
// expression through to() compiles, so the requires-expression reads the
// access and not its shape.  The door of static storage gives the one brand of
// static storage, and no door is an object.
template <class Brand>
concept ReachesRefDoor = requires(int& object) { detail::RefDoor::lend<Brand>(object); };
static_assert(!ReachesRefDoor<CheckBrand>);
static_assert(requires(int& object) { to(object); });
inline constexpr int static_target = 7;
static_assert(*ref_of_static<^^static_target>() == 7);
static_assert(std::is_same_v<decltype(ref_of_static<^^static_target>()), Ref<int const, StaticStorageBrand>>);
// A static data member and a variable template are objects of the process too.  The
// target is const exactly when the declaration of the object is.
struct StaticParts {
    int part = 8;
    static constexpr int shared = 9;
};
template <int Value>
inline constinit StaticParts static_family{Value};
inline constinit StaticParts written_object{};
static_assert(*ref_of_static<^^StaticParts::shared>() == 9);
// An object of the language linkage of C has no parent for a reflection.
extern "C" inline constexpr int crucible_check_number_of_c = 10;
static_assert(*ref_of_static<^^crucible_check_number_of_c>() == 10);
static_assert(std::is_same_v<decltype(ref_of_static<^^static_family<3>>()), Ref<StaticParts, StaticStorageBrand>>);
static_assert(std::is_same_v<decltype(ref_of_static<^^written_object>()), Ref<StaticParts, StaticStorageBrand>>);
// Each check of a life takes the Ref of a const object.  The object that code can write
// keeps the second condition of the two properties of a thread: two threads can write
// an Atomic, and they cannot write an int.
using ConstLoan = decltype(ref_of_static<^^static_target>());
using WrittenLoan = decltype(ref_of_static<^^written_object>());
inline constinit Atomic<int> shared_cell{};
using CellLoan = decltype(ref_of_static<^^shared_cell>());
static_assert(::foundation::transfer::SendableBeside<ConstLoan> && ::foundation::transfer::SendableOwned<ConstLoan>);
static_assert(::foundation::transfer::SendableBeside<CellLoan> && ::foundation::transfer::SendableOwned<CellLoan>);
static_assert(!::foundation::transfer::SendableBeside<WrittenLoan>
              && !::foundation::transfer::SendableOwned<WrittenLoan>);
static_assert(BorrowsOnlyFromCalls<ConstLoan> && BorrowsOnlyFromCalls<WrittenLoan> && !HoldsNoBorrow<ConstLoan>);
// So the Ref of an object that code can write gives no Ref of a const target, which
// would name that object as one that no thread writes.
static_assert(!std::is_constructible_v<Ref<StaticParts const, StaticStorageBrand>, WrittenLoan>);
static_assert(!std::is_constructible_v<Ref<StaticParts const, StaticStorageBrand const>,
                                       Ref<StaticParts, StaticStorageBrand const>>);
static_assert(!GivesConstRef<StaticParts, StaticStorageBrand> && GivesConstRef<StaticParts const, StaticStorageBrand>);
static_assert(GivesConstRef<StaticParts, CheckBrand> && GivesConstRef<StaticParts const, CheckBrand>);
// A const object can hold a View of ints that a thread writes.  Then the object does not
// cross, as a value with that View does not.
struct HoldsView {
    View<int const> numbers{};
};
inline constexpr HoldsView holds_view{};
using ViewLoan = decltype(ref_of_static<^^holds_view>());
static_assert(::foundation::transfer::Sendable<ViewLoan> && !::foundation::transfer::SendableBeside<ViewLoan>
              && !::foundation::transfer::SendableOwned<ViewLoan>);
// A cell can hold a borrow of an object that ends.  A thread could take that borrow out
// of the cell, so the Ref of the cell does not cross.
using BorrowCellLoan = Ref<Atomic<Option<Ref<int const, CheckBrand>>>, StaticStorageBrand>;
static_assert(!::foundation::transfer::SendableBeside<BorrowCellLoan>
              && !::foundation::transfer::SendableOwned<BorrowCellLoan>);
static_assert(!std::is_default_constructible_v<detail::RefDoor>);
static_assert(!std::is_trivially_copyable_v<detail::RefDoor>);

// A const target comes from a mutable one with the same brand, and never
// the reverse.  No brand changes into a different brand.
static_assert(std::is_convertible_v<Ref<int, CheckBrand>, Ref<int const, CheckBrand>>);
static_assert(!std::is_convertible_v<Ref<int const, CheckBrand>, Ref<int, CheckBrand>>);
static_assert(!std::is_constructible_v<Ref<int, CheckBrand>, Ref<int const, CheckBrand>>);
static_assert(!std::is_constructible_v<Ref<long, CheckBrand>, Ref<int, CheckBrand>>);
static_assert(!std::is_constructible_v<Ref<int, OtherBrand>, Ref<int, CheckBrand>>);
static_assert(!std::is_constructible_v<Ref<int const, OtherBrand>, Ref<int, CheckBrand>>);

// No conversion reaches the erased brand, with or without a const, and no
// conversion comes back from it.  erase_brand is the one door.  Each of the
// two aliases spells the erased form on purpose, and the ledger of the rule
// erased-brand admits the two.
using ErasedRef = Ref<int, ::foundation::brand::DefaultBrand>;
using ErasedConstRef = Ref<int const, ::foundation::brand::DefaultBrand>;
static_assert(!std::is_convertible_v<Ref<int, CheckBrand>, ErasedRef>);
static_assert(!std::is_constructible_v<ErasedRef, Ref<int, CheckBrand>>);
static_assert(!std::is_convertible_v<Ref<int, CheckBrand>, ErasedConstRef>);
static_assert(!std::is_constructible_v<ErasedConstRef, Ref<int const, CheckBrand>>);
static_assert(!std::is_constructible_v<Ref<int, CheckBrand>, ErasedRef>);
static_assert(std::is_convertible_v<ErasedRef, ErasedConstRef>);

// Two calls of get of an array give two fresh brands.  The two Refs reach
// one element, so same_object accepts them, and erase_brand gives each one
// on the erased brand.
consteval bool two_gets_reach_one_element() {
    FixedArray<int, 3> numbers{1, 2, 3};
    auto const first = numbers.get(1).expect("the position is below the count");
    auto const second = numbers.get(1).expect("the position is below the count");
    ErasedConstRef const erased_first = erase_brand(first);
    ErasedConstRef const erased_second = erase_brand(second);
    return !std::same_as<decltype(first), decltype(second)> && same_object(first, second)
        && same_object(erased_first, erased_second);
}
static_assert(two_gets_reach_one_element());

// erase_brand drops a brand of one instance, and no scope brand: the rule
// brand-escape reads a scope brand, and an erased Ref names none.  An erased
// Ref has no brand to drop.  The fixture neg_core_ref_erase_scope_brand shows
// the refusal of a scope brand at a call.  The Ref of the door reaches the
// same object, on the erased brand.
template <class Inner, std::size_t Position>
struct WrapsBrand final {};
template <class... Refused, class Scope = CRUCIBLE_SCOPE_BRAND>
consteval scope_result_t<Scope, bool> scope_brand_erases() {
    return ErasableBrand<Scope> || ErasableBrand<WrapsBrand<Scope, 0>>
        || ErasableBrand<WrapsBrand<WrapsBrand<Scope, 1>, 0>>;
}
static_assert(ErasableBrand<WrapsBrand<CheckBrand, 0>>);
static_assert(ErasableBrand<CheckBrand> && !ErasableBrand<::foundation::brand::DefaultBrand>);
static_assert(!scope_brand_erases());
consteval bool erases_to_the_same_object() {
    int number = 4;
    int const& read = number;
    auto const branded = to(number);
    auto const erased = erase_brand(branded);
    auto const erased_read = erase_brand(to(read));
    *erased = 5;
    return std::same_as<decltype(erased), ErasedRef const> && std::same_as<decltype(erased_read), ErasedConstRef const>
        && number == 5 && same_object(branded, erased) && same_object(erased, erased_read);
}
static_assert(erases_to_the_same_object());

// same_target compares two Options of a Ref: two empty Options, or two Refs
// of one object, with or without a const and with any two brands.
consteval bool compares_the_targets_of_two_options() {
    int first = 1;
    int second = 2;
    int const& first_read = first;
    Option<Ref<int, CheckBrand>> const empty{};
    Option<ErasedConstRef> const other_empty{};
    auto const full = some(to(first));
    auto const same = some(erase_brand(to(first_read)));
    auto const different = some(to(second));
    return same_target(empty, other_empty) && same_target(full, same) && !same_target(full, different)
        && !same_target(full, empty) && !same_target(other_empty, same);
}
static_assert(compares_the_targets_of_two_options());

// A brand is an empty class.
template <class T, class Brand>
concept Spells = requires { sizeof(Ref<T, Brand>); };
static_assert(!Spells<int, int>);
static_assert(!Spells<int, Address>);

// to() takes an lvalue only, and refuses each explicit template argument,
// so no caller names the brand or the target.
template <class T>
concept ReachesTemporary = requires { ::foundation::core::to(T{}); };
template <class T>
concept ReachesLvalue = requires(T& object) { ::foundation::core::to(object); };
template <class T>
concept NamesTarget = requires(T& object) { ::foundation::core::to<T>(object); };
template <class T, class Brand>
concept NamesBrand = requires(T& object) { ::foundation::core::to<T, Brand>(object); };
static_assert(!ReachesTemporary<int>);
static_assert(!ReachesTemporary<int const>);
static_assert(ReachesLvalue<int>);
static_assert(ReachesLvalue<int const>);
static_assert(!NamesTarget<int>);
static_assert(!NamesBrand<int, CheckBrand>);

// Each call of to() gives a brand of its own, and the target keeps the
// const of the object.  target_of gives a tag of the target, because a
// function that gives a const int by value gives a plain int.
template <class T>
struct Target {};
template <class T, class Brand>
Brand brand_of(Ref<T, Brand>);
template <class T, class Brand>
Target<T> target_of(Ref<T, Brand>);
// Two objects for the unevaluated operands below, with no definition.
extern int reached_number;
extern int const reached_constant;
static_assert(!std::is_same_v<decltype(brand_of(to(reached_number))), decltype(brand_of(to(reached_number)))>);
static_assert(::foundation::brand::IsFreshBrand<decltype(brand_of(to(reached_number)))>);
static_assert(std::is_same_v<decltype(target_of(to(reached_number))), Target<int>>);
static_assert(std::is_same_v<decltype(target_of(to(reached_constant))), Target<int const>>);

// A door gives the brand that the class of the object states, and the fresh brand
// of its call for each other class.  A stated arena tag is in
// checks/foundation/core/BumpArena.cpp.
struct StatesBrand {
    using brand_type = CheckBrand;
};
struct StatesNumber {
    using brand_type = int;
};
static_assert(std::is_same_v<carrier_brand_t<int, NoMarker>, NoMarker>);
static_assert(std::is_same_v<carrier_brand_t<StatesNumber, NoMarker>, NoMarker>);
static_assert(std::is_same_v<carrier_brand_t<StatesBrand, NoMarker>, CheckBrand>);
static_assert(std::is_same_v<carrier_brand_t<StatesBrand const&, NoMarker>, CheckBrand>);

// A class that states a scope brand tells the call of its objects and not the
// place of one: a copy can be a local of an inner call.  So a door gives it a brand
// that names the scope and is not the brand of the scope, also for a brand that
// names a scope brand in an argument.  A borrow with that brand stays in the scope
// and has no erasure, and no object of an arena of the scope keeps it.
template <class Brand>
struct StatesCall {
    using brand_type = Brand;
};
template <class Outer>
struct DerivedBrand final {};
consteval bool gives_an_object_of_a_call_no_brand_of_the_call() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    using Derived = DerivedBrand<Scope>;
    using Given = ScopedObjectBrand<Scope>;
    return arena_brand_kind_(^^Scope) == ArenaBrandKind::call && arena_brand_kind_(^^Derived) == ArenaBrandKind::call
        && brand_statement_v<StatesCall<Scope>> == BrandStatement::of_call
        && std::is_same_v<carrier_brand_t<StatesCall<Scope>, NoMarker>, Given>
        && std::is_same_v<carrier_brand_t<StatesCall<Scope> const&, NoMarker>, Given>
        && std::is_same_v<carrier_brand_t<StatesCall<Derived>, NoMarker>, ScopedObjectBrand<Derived>>
        && std::is_same_v<carrier_brand_t<StatesCall<CheckBrand>, NoMarker>, CheckBrand>
        && std::is_same_v<stated_brand_t<Scope>, Given> && std::is_same_v<stated_brand_t<CheckBrand>, CheckBrand>
        && !ErasableBrand<Given> && !LeavesScope<Ref<int, Given>, Scope>;
}
static_assert(gives_an_object_of_a_call_no_brand_of_the_call());

// A class can state the brand of static storage, and its objects can be local.  So a
// door gives an object of it a fresh brand, also when the class states the brand with
// a const, which the quarantine plugin admits into a static too.
static_assert(brand_statement_v<StatesCall<StaticStorageBrand>> == BrandStatement::of_process);
static_assert(brand_statement_v<StatesCall<StaticStorageBrand const>> == BrandStatement::of_process);
static_assert(std::is_same_v<carrier_brand_t<StatesCall<StaticStorageBrand>, NoMarker>, NoMarker>);
static_assert(std::is_same_v<carrier_brand_t<StatesCall<StaticStorageBrand> const&, NoMarker>, NoMarker>);
static_assert(std::is_same_v<carrier_brand_t<StatesCall<StaticStorageBrand const>, NoMarker>, NoMarker>);

// The target gate.
static_assert(RefTarget<int>);
static_assert(RefTarget<int const>);
static_assert(RefTarget<Abstract>);
static_assert(!RefTarget<int[2]>);
static_assert(!RefTarget<int volatile>);
static_assert(!RefTarget<int&>);
static_assert(!RefTarget<void>);

// A Ref has no compare: same_object() tells if two Refs reach one object.
static_assert(!std::equality_comparable<Ref<int, CheckBrand>>);
static_assert(!std::totally_ordered<Ref<int, CheckBrand>>);

// A Ref borrows with the dereference only, and has no get().
template <class R>
concept HasGet = requires(R ref) { ref.get(); };
static_assert(!HasGet<Ref<int, CheckBrand>>);

// The dereference and same_object() fold in a constant evaluation.
consteval bool reaches_in_constant_evaluation() {
    int first = 1;
    int second = 2;
    int const& first_read = first;
    auto const ref = to(first);
    *ref = 3;
    return first == 3 && same_object(ref, to(first_read)) && !same_object(ref, to(second));
}
static_assert(reaches_in_constant_evaluation());

// as_ref gives the payload of a named niche or plain Option as an Option of
// a Ref of a const payload with a fresh brand, one brand for each call.  The
// Option of a Ref has the size of one pointer.  A temporary Option takes the
// deleted overload, because the Ref would dangle.  An owning Option, such as
// an Option of a linear handle, takes a deleted overload too, because the Ref
// would outlive each lend that the Option counts.  The annotation
// no_start_over_bytes keeps the checked lifetime start from forging a handle.
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] LinearHandle {
    int handle = 0;
    constexpr explicit LinearHandle(int value) noexcept : handle{value} {}
    LinearHandle(LinearHandle&&) noexcept = default;
    LinearHandle(LinearHandle const&) = delete("a linear handle has one owner");
    constexpr LinearHandle& operator=(LinearHandle&& other) noexcept {
        handle = other.handle;
        return *this;
    }
};
struct PlainPair {
    int first = 0;
    int second = 0;
};
template <class Held>
Held ref_of(Option<Held>);
extern Option<int> const held_number;
extern Option<PlainPair> const held_pair;
static_assert(std::is_same_v<decltype(target_of(ref_of(as_ref(held_number)))), Target<int const>>);
static_assert(::foundation::brand::IsFreshBrand<decltype(brand_of(ref_of(as_ref(held_number))))>);
static_assert(!std::is_same_v<decltype(as_ref(held_number)), decltype(as_ref(held_number))>);
static_assert(sizeof(decltype(as_ref(held_number))) == sizeof(void*));
static_assert(std::is_same_v<decltype(target_of(ref_of(as_ref(held_pair)))), Target<PlainPair const>>);
template <class O>
constexpr bool borrows_with_as_ref = requires(O option) { as_ref(static_cast<O&&>(option)); };
static_assert(borrows_with_as_ref<Option<int>&> && borrows_with_as_ref<Option<int> const&>);
static_assert(!borrows_with_as_ref<Option<int>> && !borrows_with_as_ref<Option<int> const>);
static_assert(!borrows_with_as_ref<Option<LinearHandle>&> && !borrows_with_as_ref<Option<LinearHandle> const&>);

// The Ref reads the payload in a constant evaluation, and an empty Option
// gives no Ref.
consteval bool reads_through_as_ref() {
    Option<int> const full = Option<int>::some(9);
    Option<int> const empty{none};
    return as_ref(full).is_some_and([](auto const& ref) noexcept { return *ref == 9; }) && as_ref(empty).is_none();
}
static_assert(reads_through_as_ref());

// ── Address ────────────────────────────────────────────────────────────

// One word, and no address from an integer, from a pointer or with no object.
static_assert(sizeof(Address) == sizeof(std::uintptr_t));
static_assert(!std::is_default_constructible_v<Address>);
static_assert(!std::is_constructible_v<Address, std::uintptr_t>);
static_assert(!std::is_constructible_v<Address, int*>);
static_assert(!std::is_trivially_copyable_v<Address>);

// The constructor of an Address takes the key, and only AddressDoor builds
// a key.
static_assert(!std::is_default_constructible_v<detail::AddressOfKey>);
static_assert(!std::is_copy_constructible_v<detail::AddressOfKey>);
static_assert(!std::is_copy_assignable_v<detail::AddressOfKey>);
static_assert(!std::is_trivially_copyable_v<detail::AddressOfKey>);

// An address compares for equality and has no order.
static_assert(std::equality_comparable<Address>);
static_assert(!std::totally_ordered<Address>);

// ── AddressKey ─────────────────────────────────────────────────────────

// One word, and no key from an integer, from a pointer or with no address.
// No key is trivially copyable, so std::bit_cast reads no integer from a key.
static_assert(sizeof(AddressKey) == sizeof(std::uintptr_t));
static_assert(!std::is_default_constructible_v<AddressKey>);
static_assert(!std::is_constructible_v<AddressKey, std::uintptr_t>);
static_assert(!std::is_constructible_v<AddressKey, int*>);
static_assert(!std::is_trivially_copyable_v<AddressKey>);
static_assert(std::is_nothrow_copy_constructible_v<AddressKey>);
static_assert(std::is_nothrow_copy_assignable_v<AddressKey>);

// A key compares for equality, gives a hash of 64 bits, and has no order.
static_assert(std::equality_comparable<AddressKey>);
static_assert(!std::totally_ordered<AddressKey>);
static_assert(std::is_same_v<decltype(std::declval<AddressKey const&>().hash()), std::uint64_t>);

// The key of the null address is a constant, which a constinit table holds.
// Its hash is zero, as the hash of each key of a null pointer is.
static_assert(AddressKey::of_null() == AddressKey::of_null() && AddressKey::of_null().hash() == 0);

// A cell holds a key in one word, and two threads can use the cell at the same
// time.  The fixture neg_core_address_key_of_word shows that only a cell makes
// a key from a word.
static_assert(AtomicValue<AddressKey> && AtomicValue<Option<AddressKey>>);
static_assert(sizeof(Atomic<AddressKey>) == sizeof(std::uintptr_t));
static_assert(::foundation::transfer::Synchronized<Atomic<AddressKey>>);
static_assert(!std::is_default_constructible_v<atomic_word_key<AddressKey>>);

// A key comes from a pointer to an object or a void pointer, and not from a
// pointer to a function.
static_assert(AddressKeyTarget<int>);
static_assert(AddressKeyTarget<int const>);
static_assert(AddressKeyTarget<void>);
static_assert(AddressKeyTarget<int volatile>);
static_assert(!AddressKeyTarget<void(int)>);
static_assert(!AddressKeyTarget<int&>);
static_assert(std::is_same_v<decltype(mint_address_key(std::declval<int*>())), AddressKey>);
static_assert(std::is_same_v<decltype(mint_address_key(std::declval<void const*>())), AddressKey>);

// The alignment query takes a power of two only.
template <class A, std::size_t Alignment>
concept AsksAlignment = requires(A const& address) { address.template is_aligned<Alignment>(); };
static_assert(AsksAlignment<Address, 1>);
static_assert(AsksAlignment<Address, 4096>);
static_assert(!AsksAlignment<Address, 0>);
static_assert(!AsksAlignment<Address, 24>);

// ── Box ────────────────────────────────────────────────────────────────

// A Box gives no Ref of its object: not from a Box, a const Box or a
// temporary Box.  It lends the object through the dereference and the two
// frames, with_mut and with_view, only.
template <class B>
concept BorrowsFromTemporary = requires(B&& box) { static_cast<B&&>(box).view(); };
template <class B>
concept BorrowsFromLvalue = requires(B& box) { box.view(); };
static_assert(!BorrowsFromTemporary<Box<int>>);
static_assert(!BorrowsFromLvalue<Box<int>> && !BorrowsFromLvalue<Box<int> const>);
static_assert(!HasGet<Box<int>>);

// The control of BorrowsFromLvalue: a class with a member view().
struct ViewControl {
    [[nodiscard]] int view() const noexcept;
};
static_assert(BorrowsFromLvalue<ViewControl> && BorrowsFromLvalue<ViewControl const>);

// ── Hole ───────────────────────────────────────────────────────────────

// One pointer.  A Hole is linear: move-only, with a move and an end that do
// not throw, and not trivially copyable.
static_assert(sizeof(Hole<8, 8>) == sizeof(void*));
static_assert(sizeof(Hole<4096, 4096>) == sizeof(void*));
static_assert(::foundation::linear::is_linear_v<Hole<8, 8>>);
static_assert(!std::is_copy_constructible_v<Hole<8, 8>>);
static_assert(!std::is_copy_assignable_v<Hole<8, 8>>);
static_assert(std::is_nothrow_move_constructible_v<Hole<8, 8>>);
static_assert(std::is_nothrow_move_assignable_v<Hole<8, 8>>);
static_assert(!std::is_trivially_copyable_v<Hole<8, 8>>);
static_assert(!std::is_default_constructible_v<Hole<8, 8>>);

// No pointer becomes a Hole, and each constructor takes the key, which only
// HoleDoor builds.
static_assert(!std::is_constructible_v<Hole<8, 8>, void*>);
static_assert(!std::is_constructible_v<Hole<8, 8>, Box<std::uint64_t>&&>);
static_assert(!std::is_default_constructible_v<detail::HoleKey>);
static_assert(!std::is_copy_constructible_v<detail::HoleKey>);
static_assert(!std::is_copy_assignable_v<detail::HoleKey>);
static_assert(!std::is_trivially_copyable_v<detail::HoleKey>);

// The shape of a Hole: a size of one byte or more, and an alignment that is
// a power of two.
static_assert(HoleShape<1, 1>);
static_assert(HoleShape<24, 8>);
static_assert(!HoleShape<0, 8>);
static_assert(!HoleShape<8, 0>);
static_assert(!HoleShape<8, 12>);

// The gate of the mint of a Hole takes the allocation tag only.
static_assert(CanMintHole<8, 8, Alloc>);
static_assert(!CanMintHole<8, 8, NoMarker>);
static_assert(!CanMintHole<8, 3, Alloc>);

// A Box builds in a Hole of its exact size and alignment only.
static_assert(CanMintBoxInHole<std::uint64_t, sizeof(std::uint64_t), alignof(std::uint64_t), std::uint64_t>);
static_assert(!CanMintBoxInHole<std::uint64_t, 16, alignof(std::uint64_t)>);
static_assert(!CanMintBoxInHole<std::uint64_t, sizeof(std::uint64_t), 16>);
static_assert(!CanMintBoxInHole<std::uint32_t, sizeof(std::uint64_t), alignof(std::uint64_t)>);
static_assert(!CanMintBoxInHole<std::uint64_t, sizeof(std::uint64_t), alignof(std::uint64_t), char const*>);

// No mint of a Box takes an object that lives only in a frame.  A class that holds such
// an object as a member passes, because its own constructor names the callable.
using FrameCall = CallRef<void() noexcept>;
struct HoldsFrameCall final {
    FrameCall call = FrameCall::of<+[]() noexcept {}>();
};
static_assert(!CanMintBox<FrameCall, Alloc, void (&)() noexcept>);
static_assert(!CanMintBoxInHole<FrameCall, sizeof(FrameCall), alignof(FrameCall), void (&)() noexcept>);
static_assert(!CanMintBoxBuilt<FrameCall, Alloc, FrameCall (*)() noexcept>);
static_assert(CanMintBox<HoldsFrameCall, Alloc>);

// The mint of a Hole from a Box gives a Hole of the size and the alignment
// of the object.  The fixture neg_core_hole_of_lvalue_box shows that the
// mint takes an rvalue Box only.
static_assert(std::is_same_v<decltype(mint_hole(std::declval<Box<std::uint64_t>>())),
                             Hole<sizeof(std::uint64_t), alignof(std::uint64_t)>>);

// The gate of the captures of the read frame of a Box.  A body that holds a
// Box of the type of the frame through a reference that is not const reaches
// a writer of it, also through a closure that the body holds by value.  A body
// that holds the Box through a const reference reaches no writer, and a Box of
// another type is no target.  A body that holds a CallRef reaches an erased
// object, which the walk of the writers alone admits.  An argument of the
// read frame with arguments reaches the body by reference.  A Box of the type
// of the frame that is not const is a writer, also when it moves into the
// body, and a const one is not.  A const closure that captures the Box through
// a reference still reaches a writer of it.  The function runs nowhere: its
// body holds the closures of the checks, and no code is emitted for it.
inline void check_read_frame_bodies(Box<int>& writer, Box<int> const& reader,
                                    CallRef<void() noexcept> const& call) noexcept {
    [[maybe_unused]] auto const with_writer = [&writer](int const& value) noexcept { return value; };
    [[maybe_unused]] auto const replace = [&writer]() noexcept { static_cast<void>(writer); };
    [[maybe_unused]] auto const with_closure = [replace](int const& value) noexcept { return value; };
    [[maybe_unused]] auto const with_reader = [&reader](int const& value) noexcept { return value; };
    [[maybe_unused]] auto const with_call = [&call](int const& value) noexcept { return value; };
    using BodyWithWriter = std::remove_const_t<decltype(with_writer)>;
    using BodyWithCall = std::remove_const_t<decltype(with_call)>;

    static_assert(!ReachesNoBoxWriter<BodyWithWriter, int>);
    static_assert(!ReachesNoBoxWriter<std::remove_const_t<decltype(with_closure)>, int>);
    static_assert(ReachesNoBoxWriter<std::remove_const_t<decltype(with_reader)>, int>);
    static_assert(ReachesNoBoxWriter<BodyWithWriter, long>);
    static_assert(ReachesNoWriterOf<BodyWithCall, Box<int>>);
    static_assert(!ReachesNoBoxWriter<BodyWithCall, int>);

    static_assert(!GivesNoBoxWriter<Box<int>&, int>);
    static_assert(!GivesNoBoxWriter<Box<int>, int>);
    static_assert(GivesNoBoxWriter<Box<int> const&, int>);
    static_assert(GivesNoBoxWriter<Box<long>&, int>);
    static_assert(GivesNoBoxWriter<int&, int>);
    static_assert(!GivesNoBoxWriter<BodyWithWriter const&, int>);
    static_assert(!GivesNoBoxWriter<CallRef<void() noexcept> const&, int>);
    // The store gate admits an ErasedAddress, so the gate of an erased object
    // alone refuses it as an argument.
    static_assert(LentArgument<ErasedAddress const&> && ReachesNoWriterOf<ErasedAddress, Box<int>>);
    static_assert(!GivesNoBoxWriter<ErasedAddress const&, int>);
}

// ── The closed surface ─────────────────────────────────────────────────

// The family list of the Ref family (plan section 11.5).  Each public member
// of a type of the family is a shared verb, a language protocol or a name of
// this list.  Ref and Box have no empty state that a caller reads, so they
// take the dereference.  The test is_emptied of a Box takes the key that only
// the storage of an Option builds (the emptied niche).  The test holds_object of
// a Box is for the precondition of a door that takes the Box of its caller.
inline constexpr TextView ref_names{
    "Ref to as_ref same_object downcast KindFamily KindTagged Box mint_box BumpArena make "
    "array copy_text Slot emplace clear FnRef CallRef Address address_of is_aligned "
    "AddressKey mint_address_key of_null hash lower_by Hole mint_hole BoxWord box_word_key "
    "release_to_word claim_box is_empty is_emptied holds_object borrow borrow_unchecked BoxCell seal open"};
CRUCIBLE_CLOSED_SURFACE(ref_names, Ref<int, CheckBrand>, DereferenceProtocol);
CRUCIBLE_CLOSED_SURFACE(ref_names, Ref<int const, CheckBrand>, DereferenceProtocol);
CRUCIBLE_CLOSED_SURFACE(ref_names, Ref<Abstract, CheckBrand>, DereferenceProtocol);
CRUCIBLE_CLOSED_SURFACE(ref_names, Box<int>, DereferenceProtocol);
CRUCIBLE_CLOSED_SURFACE(ref_names, Box<OverAligned>, DereferenceProtocol);
CRUCIBLE_CLOSED_SURFACE(ref_names, Address);
CRUCIBLE_CLOSED_SURFACE(ref_names, AddressKey);
CRUCIBLE_CLOSED_SURFACE(ref_names, Hole<8, 8>);
CRUCIBLE_CLOSED_SURFACE(ref_names, BoxWord<int, WordAuthority>);
CRUCIBLE_CLOSED_SURFACE(ref_names, BoxCell<int, WordAuthority>);

}  // namespace detail::ref_checks

}  // namespace foundation::core
