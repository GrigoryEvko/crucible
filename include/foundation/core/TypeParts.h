#pragma once

// The parts of a class, read one time in each translation unit.
//
// A walk of a frame door reads each class that a body reaches: the store check
// of foundation/core/CaptureStore.h and the walks of the loan keys of
// foundation/core/KeyWalk.h read the template arguments, the bases, the members
// and the marks of each one.  A query of reflection that gives a list costs
// about 0.4 M compile instructions for each element, so the read of one class
// costs some millions, and the bodies of one unit reach the same classes again
// and again.  TypeParts holds what a walk reads of one class, and type_parts_v
// keeps it.
//
//   type_parts_v<Class>    the parts of a complete class or union
//   kept_parts_of(type)    the reflection of that variable for a type
//   held_parts_v<Class>    the bases and the data members alone, also of a
//                          borrow and of an owner
//   kept_held_parts_of(type)
//                          the reflection of that variable for a type
//   parts.run()            the parts in their order: each type argument, then
//                          the type of each value argument, then each base,
//                          then each data member, and then each member class
//                          of a family that the class states (family_base).
//                          A borrow and an owner give their arguments alone
//   is_plain_class_(type)  true for a plain class or union, with a read that
//                          costs less than a read of the parts
//
// Kept answer
//   The answer does not depend on the body, the brand or the region of a walk,
//   so one variable of each class serves each of them.  A part names its type,
//   and a walk asks for itself if a type that it reaches other than by value
//   is complete, so no kept answer holds the state of a class that a unit
//   completes later.  A type argument that is incomplete at the first read is
//   no scope brand (is_scope_brand_).  The evaluation of a variable has an
//   operation budget of its own, so the read of a class costs the budget of no
//   walk.  The kept variables are templates, and the rule specialization-home
//   refuses a specialization of one outside this header.
//
// Parts that a walk does not read
//   An arithmetic type, an enumeration, void and the null pointer hold no
//   borrow, so no part that a class holds by value names one (is_leaf_).  A
//   reference to one is a part, because an object with such a member borrows
//   its target.  A part that the class holds by value and that is plain holds a
//   borrow at no depth.  A plain class gives each object of it only values: no
//   pointer to an object, no reference, no mark of a borrow, of an owner or of a
//   secret, and no raw storage that a type argument can fill.  A class holds
//   each part by value, so the read of a part that it holds by value ends with
//   the depth of the class.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Transfer.h>
#include <foundation/core/ByteMarks.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/Owner.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Refusal.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>

namespace foundation::core {

// The mark of a handle of the base whose doors store an object only through the
// gate ArenaKeeps of foundation/core/BumpArena.h, such as the Epoch of an
// EpochArena of foundation/alloc/EpochArena.h.  An object that such a door
// stores holds borrows only of the brand of the handle, and no door of the
// handle stores a borrow in a member of it.  So a body of a frame that
// captures the handle by a reference that is not const stores no borrow of the
// frame into it, and the store check of
// foundation/core/CaptureStore.h reads the handle as no borrow slot and reads no
// member of it.  The check trusts the mark only in a class of the base, and the
// check file of each marked class pins its doors.
struct keeps_own_borrows final {};

// The mark of a slot of the base that only the store of an arena frame fills,
// such as a FrameLink of foundation/core/ArenaFrame.h.  The store takes a
// holder and a value of one frame, so the target of each borrow in the slot is
// in the arena of its holder, and it outlives each frame.  No body of a frame
// can put a borrow of its own frame into such a slot.  So the store check of
// foundation/core/CaptureStore.h reads no borrow in the slot as a borrow slot,
// and it reads the target of each one.  The check trusts the mark only in a
// class of the base, and the check file of each marked class pins that it has
// no public store, no copy and no move.
struct filled_by_frame final {};

// The mark of a class that states synchronized{} of foundation/Transfer.h and
// whose doors keep no borrow that a caller gives them.  The store check of
// foundation/core/CaptureStore.h reads a class with the mark as no borrow
// slot, also outside the base, because it checks each fact behind the mark
// one time for each class before it trusts it (synchronized_by_proof_check_v
// of foundation/core/CaptureStore.h).  A class that states the mark and fails
// the check stops the build.  The check reads a door template through the
// probe body of foundation/Transfer.h, which stands for each type that a
// caller can give.  So a class with a borrow slot and a door template that
// takes a body cannot take the mark (the fixture neg_core_proof_mark_body_door).
struct synchronized_by_proof final {};

// The mark of a class template of the base that holds a value of its first
// type argument and nothing else that borrows, such as Tagged of
// fixy/Tagged.h.  When that argument is a void*, the class holds an address
// that no reader follows: each raw pointer outside the base is a finding of
// the quarantine, so no code outside the base follows the address.
// ArenaKeeps of foundation/core/BumpArena.h and the store check of an epoch
// body of foundation/core/CaptureStore.h read such a class as no borrow
// (is_stated_address_ below).  A walk trusts the mark only in the base, and
// each other void* stays a borrow with no type, as in a CallRef or an
// Option<void*>.
struct stated_address final {};

// The mark of a class template that calls a callable whose type it hides, such as
// CallRef of foundation/core/CallRef.h.  No walk can read what such a callable
// captures or keeps.  So the store check of foundation/core/CaptureStore.h reads the
// class as a borrow slot, also behind a const reference.  The mark only refuses more,
// so it counts in each class.
struct calls_erased final {};

// The statement of a class family with a tag (foundation/core/ClassFamily.h).
// The base class of the family states the mark family_base{}, and in its own
// body the member alias class_family, a ClassFamily: the pointer to its tag
// member, the tag of an object of the base class itself, and one
// family_member for each class that derives from it, with the tag of an object
// of that class.  A reference, a pointer or a borrow of the base can name an
// object of each member class, so the kept parts of the base list each member
// class (list_family_members_), and each walk that reaches the base reaches
// the parts of each one.  The door of foundation/core/ClassFamily.h checks the
// rest of the statement.
struct family_base final {};

template <auto TagMember, auto OwnTag, class... Rows>
struct ClassFamily final {};

template <auto Tag, class Member>
struct family_member final {};

// The brand of a Ref that ref_of_static gives.  The definition is in
// foundation/core/Ref.h.
struct StaticStorageBrand;

}  // namespace foundation::core

namespace foundation::core::detail {

// The mark of a borrow of the base whose second type argument is the brand of
// the owner of its target, such as a Ref, a Link, an ArenaRun, a FrameLink
// and the first element of a run of a set of runs (foundation/core/RunSet.h).
// The slot of a set of runs states it too (FrameRunSetSlot of
// foundation/core/ArenaFrame.h): each run of the slot has that owner.
// Only the doors of the class make a value that is not empty, from a borrow of
// that brand.  A walk trusts the mark only in the base (owner_brand of
// TypeParts below).
struct names_owner_second {};

// What a class tells of one of its parts, one bit each: a reference, a const
// object (the referent of a reference, or the part itself), a mutable member,
// a type argument that is a scope brand, a plain part, the first template
// argument that is no template, and a type argument that the class owns (its
// statement of by_arguments of foundation/Transfer.h).
enum class PartFact : unsigned char {
    was_reference = 1,
    was_const = 2,
    is_mutable = 4,
    is_scope_brand = 8,
    is_plain = 16,
    is_first = 32,
    is_owned = 64,
};

[[nodiscard]] consteval unsigned char bit_of_(PartFact fact) { return static_cast<unsigned char>(fact); }

// One part of a class.  The type is bare.  kept is the reflection of the kept
// parts of a class that the parent holds by value and that is not plain, and
// null for each other part.
struct TypePart {
    std::meta::info type{};
    std::meta::info kept{};
    unsigned char facts = 0;

    [[nodiscard]] consteval bool has(PartFact fact) const { return (facts & bit_of_(fact)) != 0; }
};

// The parts that stand in TypeParts, and the most parts of one class.
inline constexpr std::size_t near_part_room = 12;
inline constexpr std::size_t wide_part_room = 512;

// The fields of some parts, in one array for each field.  GCC 16 refuses a
// constant that holds an array of a class with an element that no write
// reaches, and it takes an array of scalars.
template <std::size_t Room>
struct PartRows {
    std::meta::info types[Room]{};
    std::meta::info kept[Room]{};
    unsigned char facts[Room]{};
};

// The kept parts of a class with more than near_part_room parts.
using WideTypeParts = PartRows<wide_part_room>;

// The parts of a class in their order.
class PartRun {
public:
    template <std::size_t Room>
    consteval explicit PartRun(PartRows<Room> const& rows) : types_{rows.types}, kept_{rows.kept}, facts_{rows.facts} {}

    [[nodiscard]] consteval TypePart operator[](std::size_t index) const {
        return TypePart{types_[index], kept_[index], facts_[index]};
    }

private:
    std::meta::info const* types_ = nullptr;
    std::meta::info const* kept_ = nullptr;
    unsigned char const* facts_ = nullptr;
};

// The parts of one class.  The type arguments stand before argument_count, the
// types of the value arguments after them, and the bases and the members from
// member_start.  first_argument is the first type argument of a specialization,
// also when it is no part, and null when there is none.
struct TypeParts {
    PartRows<near_part_room> near{};
    std::meta::info wide{};
    std::size_t size = 0;
    std::size_t argument_count = 0;
    std::size_t member_start = 0;
    std::meta::info first_argument{};
    bool is_first_argument_const = false;
    // The target of a borrow, bare, and whether it is const: the type that
    // the statement of refers, refers_unique or refers_deep names, or else the
    // first type argument (borrow_target_of of foundation/Transfer.h).  Null
    // for a class that states no borrow.  The store check reads the target
    // here.
    std::meta::info borrow_target{};
    bool is_borrow_target_const = false;
    // A loan key, a keyed owner or a token of a side: a class that states
    // loan_key_mark{} (foundation/core/LoanKeyTrait.h).
    bool is_key_marked = false;
    // A class of the base that states by_arguments{}, such as a Box: it owns
    // the object of each argument with the fact is_owned.  A walk trusts the
    // mark only in the base, so a marked class outside the base gives its
    // members.
    bool states_by_arguments = false;
    // A class that states synchronized{} or payload_cell{}: it hands its values
    // in and out by value.
    bool states_cell = false;
    // A borrow or an owner, whose parts give no base and no member.  The held
    // parts give them.
    bool hides_members = false;
    // A class whose state reflection does not show (holds_unreadable_state of
    // foundation/reflect/TypeComponents.h).
    bool is_unreadable = false;
    // A class with a type argument that is a scope brand: a borrow of a frame,
    // such as ViewMut<T, Brand>, RefMut<T, Brand> or Ref<T, Brand>.
    bool is_frame_borrow = false;
    // A class that states refers{}, refers_unique{} or refers_deep{}.
    bool is_borrow = false;
    // A borrow whose const object gives only const access to its target: a
    // class of the base (is_class_of_the_base_ of foundation/reflect/Members.h) that
    // states refers_deep{}.  A walk trusts the mark only in the base, and the
    // check file of each such class pins that each const door gives a borrow
    // of a const target.
    bool gives_const_access = false;
    // An owner: a class of the base that states an owner mark or derives from
    // OwnerCore in public, with a state that owns its storage.  No rule keeps
    // the marks in the base, so a walk reads the members of a marked class
    // outside the base.
    bool is_storage_owner = false;
    // A share of a pool: a class that states shares{} of foundation/Transfer.h,
    // such as the guard of a share.  It holds the address of its pool, which it
    // does not own, so it is no owner of storage, whatever its other marks
    // state.  Its mark by_arguments<0>{} states how it moves between threads.
    bool is_share = false;
    // A handle of the base that states keeps_own_borrows{}.  The store check
    // reads it as no borrow slot.
    bool keeps_own_borrows = false;
    // A slot of the base that states filled_by_frame{}.  The store check reads
    // no borrow in it as a borrow slot.
    bool is_frame_slot = false;
    // A class that states synchronized_by_proof{}, in the base or outside it.
    // The bit is the statement alone: the store check runs the check of the
    // mark before it trusts it.  Such a class is no plain class, so each walk
    // that reaches it runs the check.
    bool states_synchronized_by_proof = false;
    // A class of the base that states refers_static{} of foundation/Transfer.h,
    // such as a StaticText: each pointer that it holds as its own data member
    // names static storage.  The read of the mark checks each constructor of
    // the class (check_refers_static_statement of foundation/Transfer.h).  The
    // store check reads such a pointer as no borrow slot, and reads each other
    // part of the class.
    bool refers_static = false;
    // The brand of the owner of the target of a borrow of the base that states
    // names_owner_second, and null for each other class.  The read takes the
    // brand by its position, the second type argument, because the base has
    // no member that names it on each such class.  The walks take the target
    // of a borrow by its position too, the first type argument.  ArenaKeeps
    // of foundation/core/BumpArena.h and the store check of an epoch body of
    // foundation/core/CaptureStore.h read the owner of a borrow here alone.
    std::meta::info owner_brand{};
    // A class of the base that states stated_address{}.
    bool states_stated_address = false;
    // A class that states calls_erased{}: it calls a callable whose type it
    // hides.
    bool states_calls_erased = false;
    // A class with an array of bytes or a union in a member.  Such a member can
    // hold a value of a type argument.  A class with no such member holds a
    // value of a type argument only in a member of a type that names it, which
    // a walk reads.
    bool holds_bytes = false;
    // A class with raw words at a depth: an array of bytes, a payload cell of
    // an integer word (an Atomic of an integer of foundation/core/Atomic.h),
    // or a base or a member that is a class, a union or an owner with raw
    // words, such as a std::array of bytes or a FixedArray of such cells
    // (holds_raw_words_).  A union holds raw words only through a member.
    // Raw words can hold a value of a type argument with no member that names
    // the argument, so a class with raw words that states no ownership stops
    // the build when its parts are read (refuse_unstated_raw_words_).
    bool holds_raw_words = false;
    // A class that states family_base{}: the base class of a class family,
    // whose parts end with each member class of its family.  Such a class is
    // no plain class.
    bool states_class_family = false;
    // A class that states secret_payload{} of foundation/core/Equatable.h.
    // Such a class is no plain class, so a plain class holds no secret at a
    // depth, and the walk of HoldsSecret (foundation/core/Zeroize.h) reads no
    // plain class.
    bool states_secret = false;
    // The marks that only the record of the bytes of a class reads
    // (foundation/core/ByteFacts.h).  A class of the base that states
    // payload_cell{}, handoff_cell{} or owns_by_number{} of
    // foundation/Transfer.h: its own words are shared between threads, go from
    // one thread to another, or are the number of a resource of the kernel.
    bool is_payload_cell = false;
    bool is_handoff_cell = false;
    bool owns_number = false;
    // A class that states closed_tag{} or no_start_over_bytes{} of
    // foundation/ByteSeal.h.
    bool holds_closed_tag = false;
    bool is_sealed = false;
    // A class of the base that states a mark of foundation/core/ByteMarks.h:
    // fills_union{}, counted_slots{}, or outside_when, which makes it the
    // carrier of a source that can be outside the process.
    bool is_union_fill = false;
    bool has_counted_slots = false;
    bool carries_source = false;
    bool is_from_outside = false;
    bool is_plain = false;

    // The parts in their order.  The parts of a class with more than
    // near_part_room parts stand in a variable of their own.
    [[nodiscard]] consteval PartRun run() const {
        if (size <= near_part_room) return PartRun{near};
        return PartRun{std::meta::extract<WideTypeParts const&>(wide)};
    }
};

[[nodiscard]] consteval bool is_class_or_union_(std::meta::info type) {
    return std::meta::is_class_type(type) || std::meta::is_union_type(type);
}

// True for a type that holds no part: an arithmetic type, an enumeration,
// void, the null pointer, each other type that is no class, union, pointer,
// array, function or pointer to member, such as a vector type, and an integer
// sequence, which is empty and can have some hundreds of template arguments.
[[nodiscard]] consteval bool is_leaf_(std::meta::info type) {
    if (is_class_or_union_(type)) {
        return std::meta::has_template_arguments(type) && std::meta::template_of(type) == ^^std::integer_sequence;
    }
    if (std::meta::is_pointer_type(type)) return false;
    if (std::meta::is_array_type(type)) {
        return is_leaf_(std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(type))));
    }
    return !std::meta::is_function_type(type) && !std::meta::is_member_pointer_type(type);
}

// True for a named tag of an arena: a member tag or a family tag
// (foundation/Brand.h).  ArenaKeeps of foundation/core/BumpArena.h and the
// store check of an epoch body of foundation/core/CaptureStore.h read the
// owner of a borrow through it.
[[nodiscard]] consteval bool is_arena_tag_(std::meta::info brand) {
    if (brand == std::meta::info{}) return false;
    std::meta::info const tag = std::meta::dealias(brand);
    return std::meta::is_class_type(tag) && std::meta::is_complete_type(tag)
        && (::foundation::reflect::carries_annotation(tag, ^^::foundation::brand::arena_member_brand)
            || ::foundation::reflect::carries_annotation(tag, ^^::foundation::brand::arena_family_brand));
}

// True for the brand of static storage.  It is one class and no mark, so no other
// class can state that it lives as long as the process.  A class can state the brand
// with a cv qualifier, and the quarantine plugin reads that form as the same brand.
[[nodiscard]] consteval bool is_process_brand_(std::meta::info brand) {
    return std::meta::dealias(std::meta::remove_cv(brand)) == ^^StaticStorageBrand;
}

// True for a class of the base that states stated_address{} and whose first
// type argument is a void*, such as a Tagged<void*, Tag> of fixy/Tagged.h:
// an address that no reader follows.  ArenaKeeps of
// foundation/core/BumpArena.h and the store check of an epoch body of
// foundation/core/CaptureStore.h read such a class as no borrow here alone,
// and read no part of it.
[[nodiscard]] consteval bool is_stated_address_(TypeParts const& parts) {
    std::meta::info const value = parts.first_argument;
    return parts.states_stated_address && value != std::meta::info{} && std::meta::is_pointer_type(value)
        && std::meta::is_void_type(std::meta::remove_pointer(value));
}

// True for raw storage that can hold a value of a type argument of its
// class: an array of bytes, or a union.
[[nodiscard]] consteval bool is_byte_storage_(std::meta::info type) {
    if (std::meta::is_union_type(type)) return true;
    if (!std::meta::is_array_type(type)) return false;
    std::meta::info const element = std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(type)));
    return element == ^^unsigned char || element == ^^char || element == ^^signed char || element == ^^std::byte;
}

[[nodiscard]] consteval bool is_marked_brand_(std::meta::info type, std::meta::info mark);

// True when a type argument of the specialization is a brand with the mark.
[[nodiscard]] consteval bool names_marked_brand_(std::meta::info specialization, std::meta::info mark) {
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(specialization);
    std::meta::info const* const first = arguments.data();
    std::size_t const count = arguments.size();
    for (std::size_t index = 0; index < count; ++index) {
        if (std::meta::is_type(first[index]) && is_marked_brand_(std::meta::dealias(first[index]), mark)) return true;
    }
    return false;
}

// The kept answer of is_marked_brand_ for one class and one mark: a
// specialization answers by its type arguments, and a closure by the mark of
// its call operator.  The tag of an arena is no such brand, also when it has no
// name and its call operator has the mark: a tag names many arenas.
template <class Class, class Mark>
consteval bool is_kept_marked_brand_() {
    if constexpr (std::meta::has_template_arguments(^^Class)) {
        return names_marked_brand_(^^Class, ^^Mark);
    } else if constexpr (requires { &Class::operator(); }) {
        return std::meta::annotations_of_with_type(^^Class::operator(), ^^Mark).size() != 0 && !is_arena_tag_(^^Class);
    } else {
        return false;
    }
}

template <class Class, class Mark>
inline constexpr bool is_marked_brand_v = is_kept_marked_brand_<Class, Mark>();

// The class that a pointer to a brand with the mark converts to, and a pointer
// to no other class.
template <class Mark>
struct MarkedBrandTest final {
    template <class Class>
        requires(is_marked_brand_v<Class, Mark>)
    consteval MarkedBrandTest(Class*) noexcept {}
};

// True for a brand with the mark: the closure type of a brand macro of
// foundation/Brand.h whose call operator holds the mark, or a class template
// specialization with such a type argument at each depth, such as the brand of
// a view of a walk of rows.  The marks are scope_brand of CRUCIBLE_SCOPE_BRAND
// and fresh_brand of CRUCIBLE_FRESH_BRAND (is_scope_brand_, is_fresh_brand_).
// This is the one rule of a marked brand in the base, and each gate and walk
// that asks the question reads it.  Such a brand has no name, so the test
// reads no named class.  A specialization has no name either, and it answers
// by its arguments alone, so the test reads no member of it.  So a named class
// and a specialization whose own call operator holds the mark are no such
// brand: a brand macro writes a closure, and the rule brand-escape of the
// quarantine plugin reads only a closure with the mark.  The test reads the
// class with its const and its volatile removed: a cv-qualified class has no
// identifier and no template arguments of its own, and a cv-qualifier changes
// no brand.  An incomplete class is no brand.  The read is the read of
// is_plain_class_ with the constraint of MarkedBrandTest.  Complexity: linear
// in the type arguments at each depth.
[[nodiscard]] consteval bool is_marked_brand_(std::meta::info type, std::meta::info mark) {
    std::meta::info const bare = std::meta::remove_cv(type);
    if (!std::meta::is_class_type(bare) || std::meta::has_identifier(bare)) return false;
    if (!std::meta::is_complete_type(bare)) return false;
    std::meta::info const marks[] = {mark};
    return std::meta::is_convertible_type(std::meta::add_pointer(bare),
                                          std::meta::substitute(^^MarkedBrandTest, marks));
}

// True for a scope brand (is_marked_brand_).
[[nodiscard]] consteval bool is_scope_brand_(std::meta::info type) {
    return is_marked_brand_(type, ^^::foundation::brand::scope_brand);
}

// True for the scope brand of a call itself: the closure of CRUCIBLE_SCOPE_BRAND, or
// the life of a call that names its bodies (is_call_life of
// foundation/reflect/TypeComponents.h).  Each other specialization that names one in an
// argument, such as RowViewBrand or BrandedElement, is a scope brand and not the brand
// of a call.  It tells a fact that the call proved, and it tells no life of an object.
[[nodiscard]] consteval bool is_call_brand_(std::meta::info type) {
    return is_scope_brand_(type)
        && (::foundation::reflect::is_call_life(type)
            || !std::meta::has_template_arguments(std::meta::remove_cv(type)));
}

// True for a fresh brand (is_marked_brand_).
[[nodiscard]] consteval bool is_fresh_brand_(std::meta::info type) {
    return is_marked_brand_(type, ^^::foundation::brand::fresh_brand);
}

// The refusal of a class with more than wide_part_room parts.  Only the list of
// such a class instantiates it.  The condition depends on Class and is false
// for each class.
template <class Class>
consteval bool refuse_class_of_many_parts_() {
    static_assert(sizeof(Class) == 0,
                  "the walk of a frame door reads at most 512 parts of one class, and this class has more: divide the "
                  "class, or raise wide_part_room of foundation/core/TypeParts.h");
    return false;
}

template <class Class>
inline constexpr bool refuses_class_of_many_parts_v = refuse_class_of_many_parts_<Class>();

// The refusal of a class that can hold a value of a type argument in raw
// words and that states no ownership (refuse_unstated_raw_words_).  Only the
// list of such a class instantiates it.  The condition depends on Class and
// is false for each class.
template <class Class>
consteval bool refuse_unstated_raw_words_of_() {
    static_assert(sizeof(Class) == 0,
                  "this class holds raw words (an array of bytes or an atomic word), and no base and no member of it "
                  "names a type argument that can hold a value, so no walk reads what the words hold: state "
                  "by_arguments{} or payload_cell{} of foundation/Transfer.h on a class of the base, or hold the "
                  "value in a member of its type");
    return false;
}

template <class Class>
inline constexpr bool refuses_unstated_raw_words_v = refuse_unstated_raw_words_of_<Class>();

// The refusal of a class that states family_base{} with no statement that the
// read takes (list_family_members_).  Only the list of such a class
// instantiates it.  The condition depends on Class and is false for each class.
template <class Class>
consteval bool refuse_unread_family_statement_() {
    static_assert(sizeof(Class) == 0,
                  "this class states family_base{}, and its own member alias class_family is no ClassFamily whose "
                  "rows each name a class that derives from it: state using class_family = ClassFamily<&Class::tag, "
                  "the own tag, family_member<tag, Derived>...> in the body of the class "
                  "(foundation/core/ClassFamily.h)");
    return false;
}

template <class Class>
inline constexpr bool refuses_unread_family_statement_v = refuse_unread_family_statement_<Class>();

// The refusal of a read of a family base before each member class of its
// family is complete.  The kept parts of the base would miss the parts of
// that class in the whole unit.  The condition depends on Class and is false
// for each class.
template <class Class>
consteval bool refuse_family_read_before_its_members_() {
    static_assert(sizeof(Class) == 0,
                  "a walk reads this family base before the definition of each member class of its family, so its "
                  "kept parts would miss a member class: define each class of the family before a gate reads the "
                  "base (foundation/core/ClassFamily.h)");
    return false;
}

template <class Class>
inline constexpr bool refuses_family_read_before_its_members_v = refuse_family_read_before_its_members_<Class>();

// The list of the parts of one class.  The rows keep the first Room parts, and
// size counts each one.
template <std::size_t Room>
class PartList {
public:
    consteval explicit PartList(PartRows<Room>& rows) : rows_{rows} {}

    consteval void push(std::meta::info type, std::meta::info kept, unsigned char facts) {
        if (size_ < Room) {
            rows_.types[size_] = type;
            rows_.kept[size_] = kept;
            rows_.facts[size_] = facts;
        }
        ++size_;
    }

    [[nodiscard]] consteval std::size_t size() const { return size_; }

private:
    PartRows<Room>& rows_;
    std::size_t size_ = 0;
};

// The two reads of one class: each part, as TypeParts gives them, or the bases
// and the members alone.
enum class PartRead : unsigned char {
    each,
    held,
};

// The two lists of the parts of one class.  They are templates on their room
// and their read, so a unit that reads no class instantiates no read.
template <std::size_t Room, PartRead Read>
[[nodiscard]] consteval TypeParts list_type_parts_(std::meta::info type);
template <std::size_t Room, PartRead Read>
[[nodiscard]] consteval PartRows<Room> list_wide_type_parts_(std::meta::info type);

// The kept parts of one class (the kept answer).
template <class Class>
inline constexpr TypeParts type_parts_v = list_type_parts_<near_part_room, PartRead::each>(^^Class);

// The kept parts of a class with more than near_part_room parts.
template <class Class>
inline constexpr WideTypeParts wide_type_parts_v = list_wide_type_parts_<wide_part_room, PartRead::each>(^^Class);

// The kept bases and members of one class, also of a borrow and of an owner.
// The argument_count and the member_start of these parts are zero.
template <class Class>
inline constexpr TypeParts held_parts_v = list_type_parts_<near_part_room, PartRead::held>(^^Class);

// The kept held parts of a class with more than near_part_room held parts.
template <class Class>
inline constexpr WideTypeParts wide_held_parts_v = list_wide_type_parts_<wide_part_room, PartRead::held>(^^Class);

// The reflection of the kept parts of a complete class or union.
[[nodiscard]] consteval std::meta::info kept_parts_of(std::meta::info type) {
    std::meta::info const arguments[] = {type};
    return std::meta::substitute(^^type_parts_v, arguments);
}

// The reflection of the kept held parts of a complete class or union.
[[nodiscard]] consteval std::meta::info kept_held_parts_of(std::meta::info type) {
    std::meta::info const arguments[] = {type};
    return std::meta::substitute(^^held_parts_v, arguments);
}

// The class that a pointer to a plain class converts to, and a pointer to no
// other class.
struct PlainClassTest final {
    template <class Class>
        requires(type_parts_v<Class>.is_plain)
    consteval PlainClassTest(Class*) noexcept {}
};

// True for a plain class or union.  The type is complete.  The trait takes two
// reflections, and substitute takes a range, which the compiler reads through
// the concepts of the ranges library at each call.  So this read of a kept
// answer costs fewer compile instructions than a read through
// kept_parts_of.  The answer is the constraint of one constructor
// of PlainClassTest, so it is the kept answer itself.
[[nodiscard]] consteval bool is_plain_class_(std::meta::info type) {
    return std::meta::is_convertible_type(std::meta::add_pointer(type), ^^PlainClassTest);
}

// True for a byte: the element of an array that holds raw bytes.
[[nodiscard]] consteval bool is_byte_type_(std::meta::info type) {
    std::meta::info const bare = std::meta::dealias(std::meta::remove_cv(type));
    return bare == ^^unsigned char || bare == ^^char || bare == ^^signed char || bare == ^^char8_t
        || bare == ^^std::byte;
}

// True for a word cell: a class that states payload_cell{} of
// foundation/Transfer.h and holds an integer, such as an Atomic of an integer.
// Its bits can hold a value of another type.
[[nodiscard]] consteval bool is_word_cell_(std::meta::info type) {
    if (!std::meta::is_class_type(type) || !std::meta::has_template_arguments(type)) return false;
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(type);
    if (arguments.empty() || !std::meta::is_type(arguments[0])) return false;
    return std::meta::is_integral_type(std::meta::dealias(arguments[0]))
        && ::foundation::reflect::carries_annotation(type, ^^::foundation::transfer::payload_cell);
}

// The class that a pointer to a class with raw words converts to, as
// PlainClassTest is for a plain class.  The answer is the kept answer of the
// class.
struct RawWordsTest final {
    template <class Class>
        requires(type_parts_v<Class>.holds_raw_words)
    consteval RawWordsTest(Class*) noexcept {}
};

// The same test for an owner, whose kept parts read no member: its kept held
// parts list its members, such as the array of words of a FixedArray.
struct OwnedRawWordsTest final {
    template <class Class>
        requires(type_parts_v<Class>.is_storage_owner && held_parts_v<Class>.holds_raw_words)
    consteval OwnedRawWordsTest(Class*) noexcept {}
};

// True when a part of this bare type holds raw words (holds_raw_words of
// TypeParts): an array of bytes, a word cell, or a class, a union or an owner
// with raw words in a base or a member.  Complexity: one read of the kept
// answer of a class, and one more for an owner.
[[nodiscard]] consteval bool holds_raw_words_(std::meta::info type) {
    std::meta::info const bare = std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(type)));
    if (is_byte_type_(bare)) return std::meta::is_array_type(std::meta::dealias(type));
    if (!is_class_or_union_(bare) || !std::meta::is_complete_type(bare)) return false;
    if (is_word_cell_(bare)) return true;
    std::meta::info const pointer = std::meta::add_pointer(bare);
    return std::meta::is_convertible_type(pointer, ^^RawWordsTest)
        || std::meta::is_convertible_type(pointer, ^^OwnedRawWordsTest);
}

// The class that a pointer to a class with raw words in its own bases or
// members converts to.  It reads the kept held parts, which list the members of
// an owner too.
struct HeldRawWordsTest final {
    template <class Class>
        requires(held_parts_v<Class>.holds_raw_words)
    consteval HeldRawWordsTest(Class*) noexcept {}
};

// True when a base or a member of the complete class holds raw words, also
// for an owner, whose kept parts read no member.  An owner such as a Lazy
// holds its value in such words.  Complexity: one read of a kept answer.
[[nodiscard]] consteval bool holds_raw_words_in_place_(std::meta::info type) {
    return std::meta::is_convertible_type(std::meta::add_pointer(type), ^^HeldRawWordsTest);
}

// True when the type names the argument: the argument itself, an object
// behind a pointer, a reference or an array of it, a type argument of a
// specialization that names it, or a member of a class that is no
// specialization, such as an anonymous union or a nested struct, that names
// it.  A function type names no value, so it names no argument.  Complexity:
// linear in the parts of the type to a depth of four classes.
[[nodiscard]] consteval bool names_argument_(std::meta::info type, std::meta::info argument, int depth) {
    std::meta::info bare = std::meta::dealias(std::meta::remove_cvref(type));
    while (bare != argument && (std::meta::is_pointer_type(bare) || std::meta::is_array_type(bare))) {
        bare = std::meta::dealias(std::meta::remove_cv(
            std::meta::is_pointer_type(bare) ? std::meta::remove_pointer(bare) : std::meta::remove_all_extents(bare)));
    }
    if (bare == argument) return true;
    if (!is_class_or_union_(bare) || depth == 0) return false;
    if (std::meta::has_template_arguments(bare)) {
        std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(bare);
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            if (std::meta::is_type(arguments[index]) && names_argument_(arguments[index], argument, depth - 1)) {
                return true;
            }
        }
        return false;
    }
    if (!std::meta::is_complete_type(bare)) return false;
    // A nested struct and an anonymous union give their members in public.  A
    // private member that names the argument is not read, so the class stops
    // the build, which a statement of ownership corrects.
    std::meta::access_context const in_public = std::meta::access_context::unprivileged();
    std::vector<std::meta::info> const members = std::meta::nonstatic_data_members_of(bare, in_public);
    for (std::size_t index = 0; index < members.size(); ++index) {
        if (names_argument_(std::meta::type_of(members[index]), argument, depth - 1)) return true;
    }
    return false;
}

[[nodiscard]] consteval bool is_plain_held_(std::meta::info type);

// True when a value of the type can stand in the bytes of the holder: no
// incomplete class (a tag), no class that derives from the holder (the argument
// of a base in the form of CRTP), no type larger than the holder, and no class
// that holds the holder.  The type is bare and no leaf.
[[nodiscard]] consteval bool fits_in_words_(std::meta::info type, std::meta::info holder) {
    bool const is_class = is_class_or_union_(type);
    if (is_class && !std::meta::is_complete_type(type)) return false;
    if (is_class && std::meta::is_base_of_type(holder, type)) return false;
    if (std::meta::size_of(type) > std::meta::size_of(holder)) return false;
    return !is_class || !names_argument_(type, holder, 4);
}

// True for a type argument whose value the raw words of the holder can hold
// (fits_in_words_), and that a gate of a borrow must read: no plain part (a
// leaf, a plain class, a pointer to a function), which holds no borrow.  The
// test of a plain part comes last, because it reads the parts of the argument,
// and the parts of an argument that holds the holder read the holder.
[[nodiscard]] consteval bool can_hold_a_value_(std::meta::info argument, std::meta::info holder) {
    std::meta::info const bare = std::meta::dealias(std::meta::remove_cvref(argument));
    if (is_leaf_(bare) || std::meta::is_function_type(bare)) return false;
    return fits_in_words_(bare, holder) && !is_plain_held_(bare);
}

// Stops the build for a specialization with raw words that states no
// ownership, when a type argument can hold a value and no base and no member
// names it.  The words of such a class can hold the value, and no walk reads
// it, so each gate of a borrow would pass a class that holds one.  The caller
// tests the marks of the class.  Complexity: linear in the type arguments times
// the parts that names_argument_ reads.
[[nodiscard]] consteval bool refuse_unstated_raw_words_(std::meta::info type, std::vector<std::meta::info> const& bases,
                                                        std::vector<std::meta::info> const& members) {
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(type);
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        if (!std::meta::is_type(arguments[index]) || !can_hold_a_value_(arguments[index], type)) continue;
        std::meta::info const argument = std::meta::dealias(std::meta::remove_cvref(arguments[index]));
        bool is_named = false;
        for (std::size_t base = 0; base < bases.size() && !is_named; ++base) {
            is_named = names_argument_(std::meta::type_of(bases[base]), argument, 4);
        }
        for (std::size_t member = 0; member < members.size() && !is_named; ++member) {
            is_named = names_argument_(std::meta::type_of(members[member]), argument, 4);
        }
        if (is_named) continue;
        std::meta::info const refused[] = {type};
        return std::meta::extract<bool>(std::meta::substitute(^^refuses_unstated_raw_words_v, refused));
    }
    return false;
}

// True for a template argument that is a value or an object, whose type can
// name a class.
[[nodiscard]] consteval bool is_value_argument_(std::meta::info argument) {
    return std::meta::is_value(argument) || std::meta::is_object(argument);
}

// Adds the type of each value argument that is no leaf to the list.  first_place
// is the place of the first argument that is a type or a value argument.
template <std::size_t Room>
consteval void list_value_arguments_(PartList<Room>& list, std::vector<std::meta::info> const& arguments,
                                     std::size_t first_place) {
    for (std::size_t index = first_place; index < arguments.size(); ++index) {
        if (!is_value_argument_(arguments[index])) continue;
        std::meta::info const declared = std::meta::dealias(std::meta::type_of(arguments[index]));
        std::meta::info const bare = ::foundation::reflect::bare_type(declared);
        if (is_leaf_(bare)) continue;
        unsigned char facts = index == first_place ? bit_of_(PartFact::is_first) : 0;
        if (std::meta::is_reference_type(declared)) {
            facts = static_cast<unsigned char>(facts | bit_of_(PartFact::was_reference));
        }
        list.push(bare, std::meta::info{}, facts);
    }
}

// Adds each type argument that is no leaf to the list, and then the type of each
// value argument, and reads the facts of the class that its arguments give.
template <std::size_t Room>
consteval void list_arguments_(TypeParts& parts, PartList<Room>& list, std::meta::info type) {
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(type);
    std::meta::info const* const first = arguments.data();
    std::size_t const count = arguments.size();
    std::size_t first_place = count;
    bool has_value_arguments = false;
    ::foundation::transfer::detail::OwnedArguments const owned =
        ::foundation::reflect::has_annotations(type) ? ::foundation::transfer::detail::owned_arguments_of(type)
                                                     : ::foundation::transfer::detail::OwnedArguments{};
    // The position of an argument in the list of the type and value arguments,
    // as by_arguments counts it (foundation/Transfer.h).
    std::size_t next_position = 0;
    for (std::size_t index = 0; index < count; ++index) {
        std::meta::info const argument = first[index];
        if (!std::meta::is_type(argument)) {
            if (!is_value_argument_(argument)) continue;
            ++next_position;
            if (first_place == count) first_place = index;
            std::meta::info const value_type = std::meta::dealias(std::meta::type_of(argument));
            has_value_arguments = has_value_arguments
                               || (!std::meta::is_arithmetic_type(value_type) && !std::meta::is_enum_type(value_type));
            continue;
        }
        std::size_t const position = next_position;
        ++next_position;
        bool const is_first = first_place == count;
        if (is_first) first_place = index;
        std::meta::info const declared = std::meta::dealias(argument);
        bool const is_const = std::meta::is_const_type(std::meta::remove_reference(declared));
        std::meta::info const bare = ::foundation::reflect::bare_type(declared);
        if (parts.first_argument == std::meta::info{}) {
            parts.first_argument = bare;
            parts.is_first_argument_const = is_const;
        }
        if (is_leaf_(bare)) continue;
        unsigned char facts = is_const ? bit_of_(PartFact::was_const) : 0;
        if (is_first) facts = static_cast<unsigned char>(facts | bit_of_(PartFact::is_first));
        if (owned.owns(position)) facts = static_cast<unsigned char>(facts | bit_of_(PartFact::is_owned));
        if (std::meta::is_reference_type(declared)) {
            facts = static_cast<unsigned char>(facts | bit_of_(PartFact::was_reference));
        }
        if (is_scope_brand_(bare)) {
            facts = static_cast<unsigned char>(facts | bit_of_(PartFact::is_scope_brand));
            parts.is_frame_borrow = parts.is_frame_borrow || !std::meta::is_reference_type(declared);
        }
        list.push(bare, std::meta::info{}, facts);
    }
    parts.argument_count = list.size();
    if (has_value_arguments) list_value_arguments_(list, arguments, first_place);
}

// The second type argument of a specialization, bare, or a null reflection
// when it has fewer than two.  A value argument does not count.  Complexity:
// linear in the template arguments of the class.
[[nodiscard]] consteval std::meta::info second_type_argument_(std::meta::info type) {
    if (!std::meta::has_template_arguments(type)) return std::meta::info{};
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(type);
    std::meta::info const* const first = arguments.data();
    std::size_t const count = arguments.size();
    std::size_t types = 0;
    for (std::size_t index = 0; index < count; ++index) {
        if (!std::meta::is_type(first[index])) continue;
        if (types == 1) return ::foundation::reflect::bare_type(std::meta::dealias(first[index]));
        ++types;
    }
    return std::meta::info{};
}

// The first type argument of a specialization, bare, or a null reflection
// when it has none: the resource that a borrow by number names.  A value
// argument does not count.  Complexity: linear in the template arguments of
// the class.
[[nodiscard]] consteval std::meta::info first_type_argument_(std::meta::info type) {
    if (!std::meta::has_template_arguments(type)) return std::meta::info{};
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(type);
    std::meta::info const* const first = arguments.data();
    std::size_t const count = arguments.size();
    for (std::size_t index = 0; index < count; ++index) {
        if (std::meta::is_type(first[index])) return ::foundation::reflect::bare_type(std::meta::dealias(first[index]));
    }
    return std::meta::info{};
}

// The depth of the walk of holds_address_at_.  A class that nests deeper
// holds no address for the walk, so its borrow statement refuses (fail
// closed).
inline constexpr int address_walk_depth = 64;

// True when a value of the type holds a pointer or a reference, at each depth
// of its bases, its members and the elements of its arrays (the numbers of
// foundation/Transfer.h).  The walk reads the parts that member_components_of
// gives.  A member pointer names no object, and a class that the unit only
// declares holds no address.  A specialization of a class template counts as
// an address and the walk reads none of its members, because such a read makes
// the compiler instantiate each member function with a deduced result, also
// over an argument that the unit only declares.  Complexity: linear in the
// subobject declarations that the walk reaches, and the walk stops at the first
// address.
[[nodiscard]] consteval bool holds_address_at_(std::meta::info spelled, int depth) {
    namespace refl = ::foundation::reflect;
    std::meta::info const named = std::meta::dealias(spelled);
    if (std::meta::is_reference_type(named)) return true;
    std::meta::info const type = std::meta::remove_cv(std::meta::remove_all_extents(std::meta::remove_cv(named)));
    if (std::meta::is_pointer_type(type) || std::meta::has_template_arguments(type)) return true;
    if (depth > address_walk_depth || (!std::meta::is_class_type(type) && !std::meta::is_union_type(type))
        || !std::meta::is_complete_type(type)) {
        return false;
    }
    for (refl::TypeNode const& part : refl::member_components_of(refl::TypeNode{type, true})) {
        if (part.was_reference || holds_address_at_(part.type, depth + 1)) return true;
    }
    return false;
}

// The refusal of a borrow class that names no object (the numbers of
// foundation/Transfer.h).  The check reads a specialization of the variable
// below, which stops the build.  Its two messages give the rule and the class.
template <std::meta::info Class>
consteval bool refuse_number_borrow_() {
    static_assert(Class == std::meta::info{},
                  "transfer: a class states refers{}, refers_unique{} or refers_deep{}, and it holds no pointer and no "
                  "reference, so it names no object that a rule can follow to its owner.  A class that refers to a "
                  "resource of the kernel by its number states refers_by_number{}, and its first type argument names "
                  "the resource (the numbers of foundation/Transfer.h).  The next message names the class");
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Class));
    return false;
}

template <std::meta::info Class>
inline constexpr bool number_borrow_refusal_ = refuse_number_borrow_<Class>();

// Stops the build when a complete borrow class holds no pointer and no
// reference, and it states no refers_by_number{} with a first type argument
// that names the resource.  read_marks_ runs it for each borrow class that a
// walk reads, in the base and outside it.  A specialization of a class
// template gets no check: a read of its members makes the compiler
// instantiate each member function with a deduced result, also over an
// argument that the unit only declares (list_parts_ reads no member of a
// borrow that is a specialization for the same reason).  The kind
// number-borrow of the quarantine plugin reads such a class.
consteval void check_refers_number_statement_(std::meta::info type) {
    if (std::meta::has_template_arguments(type) || !std::meta::is_complete_type(type)) return;
    if (holds_address_at_(type, 0)) return;
    if (::foundation::reflect::carries_annotation(type, ^^::foundation::transfer::refers_by_number)
        && first_type_argument_(type) != std::meta::info{}) {
        return;
    }
    std::meta::info const arguments[] = {std::meta::reflect_constant(type)};
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^number_borrow_refusal_, arguments)));
}

// Stops the build at a class that states secret_payload{} and has a trivial
// copy, a trivial assignment or the trivial copy of its bytes, as a linear
// class with no linear shape does (foundation/Linear.h).  Such a class leaves a
// second secret behind.  So no reader of a secret gets an answer for it.
consteval void check_secret_shape_(std::meta::info type) {
    if (std::meta::is_trivially_copyable_type(type) || std::meta::is_trivially_copy_constructible_type(type)
        || std::meta::is_trivially_copy_assignable_type(type)) {
        ::foundation::reflect::refuse_at_compile_time(
            u8"secret_payload: a class carries the annotation secret_payload and has a trivial copy, so a copy of its "
            u8"bytes leaves a second secret in memory that no holder clears.  Delete its copy, and give it a move that "
            u8"clears the source and a destructor that clears the value, as fixy::Secret does.",
            type);
    }
}

// Stops the build at a class outside the base that carries outside_when of
// foundation/core/ByteMarks.h.
consteval void refuse_source_outside_the_base_(std::meta::info type) {
    ::foundation::reflect::refuse_at_compile_time(
        u8"outside_when: a class outside the base states the source of its bytes by hand.  The source of a value "
        u8"follows from its type: hold the value in a Tagged of fixy/Tagged.h, whose tag names the source.  The next "
        u8"message names the class",
        type);
}

// Stops the build at a union outside the base that carries counted_slots of
// foundation/core/ByteMarks.h.
consteval void refuse_slots_outside_the_base_(std::meta::info type) {
    ::foundation::reflect::refuse_at_compile_time(
        u8"counted_slots: a union outside the base states that a count tells which of its slots hold a value, and no "
        u8"door of the base keeps that count.  Hold the values in a FixedList or a SmallList.  The next message names "
        u8"the union",
        type);
}

// Reads the marks of the class that a walk reads: is_borrow, borrow_target
// and gives_const_access, is_storage_owner and the marks of an owner, the key
// mark, keeps_own_borrows, filled_by_frame, refers_static, is_share, the
// statement of synchronized_by_proof, owner_brand, states_stated_address,
// states_calls_erased, states_class_family, states_secret, and the marks that
// only the record of the bytes of the class reads (foundation/core/ByteFacts.h).
consteval void read_marks_(TypeParts& parts, std::meta::info type) {
    namespace tr = ::foundation::transfer;
    bool states_owner = false;
    bool owns_arguments = false;
    bool refers_deep = false;
    bool keeps_own = false;
    bool fills_by_frame = false;
    bool refers_static = false;
    bool names_owner = false;
    bool states_address = false;
    bool is_handoff_cell = false;
    bool owns_number = false;
    bool fills = false;
    bool counts_slots = false;
    std::vector<std::meta::info> const annotations = std::meta::annotations_of(type);
    std::meta::info const* const first = annotations.data();
    std::size_t const count = annotations.size();
    for (std::size_t index = 0; index < count; ++index) {
        std::meta::info const mark = std::meta::dealias(std::meta::remove_cv(std::meta::type_of(first[index])));
        if (mark == ^^tr::refers || mark == ^^tr::refers_unique) {
            parts.is_borrow = true;
        } else if (mark == ^^tr::refers_deep) {
            parts.is_borrow = true;
            refers_deep = true;
        } else if (tr::detail::is_by_arguments(first[index])) {
            states_owner = true;
            owns_arguments = true;
        } else if (mark == ^^tr::synchronized || mark == ^^tr::payload_cell) {
            states_owner = true;
            parts.states_cell = true;
            parts.is_payload_cell = parts.is_payload_cell || mark == ^^tr::payload_cell;
        } else if (mark == ^^tr::handoff_cell) {
            is_handoff_cell = true;
        } else if (mark == ^^tr::owns_by_number) {
            owns_number = true;
        } else if (mark == ^^owns_its_storage) {
            states_owner = true;
        } else if (mark == ^^loan_key_mark) {
            parts.is_key_marked = true;
        } else if (mark == ^^keeps_own_borrows) {
            keeps_own = true;
        } else if (mark == ^^filled_by_frame) {
            fills_by_frame = true;
        } else if (mark == ^^tr::refers_static) {
            refers_static = true;
        } else if (mark == ^^tr::shares) {
            parts.is_share = true;
        } else if (mark == ^^synchronized_by_proof) {
            parts.states_synchronized_by_proof = true;
        } else if (mark == ^^names_owner_second) {
            names_owner = true;
        } else if (mark == ^^stated_address) {
            states_address = true;
        } else if (mark == ^^calls_erased) {
            parts.states_calls_erased = true;
        } else if (mark == ^^family_base) {
            parts.states_class_family = true;
        } else if (mark == ^^secret_payload) {
            parts.states_secret = true;
        } else if (mark == ^^closed_tag) {
            parts.holds_closed_tag = true;
        } else if (mark == ^^::foundation::lifetime::no_start_over_bytes) {
            parts.is_sealed = true;
        } else if (mark == ^^fills_union) {
            fills = true;
        } else if (mark == ^^counted_slots) {
            counts_slots = true;
        } else if (std::meta::has_template_arguments(mark) && std::meta::template_of(mark) == ^^outside_when) {
            parts.carries_source = true;
            parts.is_from_outside = mark == ^^outside_when<true>;
        }
    }
    if (parts.is_borrow) {
        // A borrow class names its object by a pointer or a reference, or it
        // states refers_by_number{}: the check stops the build otherwise.
        check_refers_number_statement_(type);
        tr::detail::BorrowTarget const target = tr::detail::borrow_target_of(type);
        if (target.is_found) {
            parts.borrow_target = target.node.type;
            parts.is_borrow_target_const = target.node.was_const;
        }
    }
    if (!states_owner && !refers_deep && !keeps_own && !fills_by_frame && !refers_static && !names_owner
        && !states_address && !is_handoff_cell && !owns_number && !fills && !counts_slots && !parts.carries_source) {
        return;
    }
    bool const is_of_the_base = ::foundation::reflect::is_class_of_the_base_(type);
    parts.is_payload_cell = parts.is_payload_cell && is_of_the_base;
    parts.is_handoff_cell = is_handoff_cell && is_of_the_base;
    parts.owns_number = owns_number && is_of_the_base;
    parts.is_union_fill = fills && is_of_the_base;
    parts.has_counted_slots = counts_slots;
    if (counts_slots && !is_of_the_base) refuse_slots_outside_the_base_(type);
    if (parts.carries_source && !is_of_the_base) refuse_source_outside_the_base_(type);
    if (names_owner && is_of_the_base) parts.owner_brand = second_type_argument_(type);
    parts.states_stated_address = states_address && is_of_the_base;
    parts.is_storage_owner = states_owner && is_of_the_base && !parts.is_share;
    parts.states_by_arguments = owns_arguments && is_of_the_base;
    parts.gives_const_access = refers_deep && is_of_the_base;
    parts.keeps_own_borrows = keeps_own && is_of_the_base;
    parts.is_frame_slot = fills_by_frame && is_of_the_base;
    // The check of the constructors of a class that states refers_static{}
    // stops the build when one of them can take a pointer of the run time.
    if (refers_static && is_of_the_base) tr::detail::check_refers_static_statement(type);
    parts.refers_static = refers_static && is_of_the_base;
}

// True when the state of a core states releases_nothing as true.  The read is
// the concept ReleasesNothing of foundation/core/Owner.h, which selects the
// trivial end of the core, so the two reads give one answer: a member that the
// state inherits counts, and a private member does not.  No unit can
// specialize a concept.
[[nodiscard]] consteval bool releases_nothing_(std::meta::info state) {
    return std::meta::extract<bool>(std::meta::substitute(^^ReleasesNothing, {state}));
}

// The state of the public OwnerCore among the bases, when it owns its storage,
// or a null reflection.  Each owner of the base derives from OwnerCore in
// public.  A state that releases nothing, such as the run of a region, names
// storage of another owner, so its core owns no storage, and a walk reads its
// members.
[[nodiscard]] consteval std::meta::info storage_core_state_(std::vector<std::meta::info> const& bases) {
    for (std::size_t index = 0; index < bases.size(); ++index) {
        std::meta::info const base = std::meta::dealias(std::meta::type_of(bases[index]));
        bool const is_core = std::meta::has_template_arguments(base) && std::meta::template_of(base) == ^^OwnerCore;
        if (!is_core || !std::meta::is_public(bases[index])) continue;
        std::meta::info const state = std::meta::dealias(std::meta::template_arguments_of(base)[0]);
        return releases_nothing_(state) ? std::meta::info{} : state;
    }
    return std::meta::info{};
}

// Reads the owner that no mark states: a class of the base that derives from a
// core that owns its storage.  storage_state is the state of that core, or a
// null reflection.  read_marks_ runs first.
consteval void read_core_owner_(TypeParts& parts, std::meta::info type, std::meta::info storage_state) {
    if (parts.is_storage_owner || parts.is_share || storage_state == std::meta::info{}) return;
    parts.is_storage_owner = ::foundation::reflect::is_class_of_the_base_(type);
}

// True for a class that is not empty and whose state reflection does not show
// (is_unreadable of TypeParts).
[[nodiscard]] consteval bool shows_no_state_(std::meta::info type, std::vector<std::meta::info> const& bases,
                                             std::vector<std::meta::info> const& members) {
    return bases.size() == 0 && members.size() == 0 && !std::meta::has_template_arguments(type)
        && !std::meta::is_empty_type(type);
}

// True for a part that a class holds by value and that is plain: a plain class,
// a pointer to a function, a pointer to member, and an array of plain elements.
// The part is bare and no leaf.
[[nodiscard]] consteval bool is_plain_held_(std::meta::info type) {
    if (is_class_or_union_(type)) return is_plain_class_(type);
    if (std::meta::is_pointer_type(type)) return std::meta::is_function_type(std::meta::remove_pointer(type));
    if (!std::meta::is_array_type(type)) return true;
    std::meta::info const element = std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(type)));
    return is_leaf_(element) || is_plain_held_(element);
}

// Adds the part that the class holds by value to the list, with the facts.
// True when the part is plain.
template <std::size_t Room>
[[nodiscard]] consteval bool list_held_(PartList<Room>& list, std::meta::info type, unsigned char facts) {
    bool const is_plain = is_plain_held_(type);
    std::meta::info kept{};
    if (is_plain) {
        facts = static_cast<unsigned char>(facts | bit_of_(PartFact::is_plain));
    } else if (is_class_or_union_(type)) {
        kept = kept_parts_of(type);
    }
    list.push(type, kept, facts);
    return is_plain;
}

// Adds each base of the class to the list.  True when each base is plain.
template <std::size_t Room>
[[nodiscard]] consteval bool list_bases_(PartList<Room>& list, std::vector<std::meta::info> const& bases) {
    std::meta::info const* const first = bases.data();
    std::size_t const count = bases.size();
    bool is_plain = true;
    for (std::size_t index = 0; index < count; ++index) {
        std::meta::info const bare = ::foundation::reflect::bare_type(std::meta::type_of(first[index]));
        is_plain = list_held_(list, bare, 0) && is_plain;
    }
    return is_plain;
}

// Adds each data member of the class to the list: each member that is a
// reference, and each other member that is no leaf.  True when each member is
// plain, which a reference never is.
template <std::size_t Room>
[[nodiscard]] consteval bool list_members_(TypeParts& parts, PartList<Room>& list,
                                           std::vector<std::meta::info> const& members) {
    std::meta::info const* const first = members.data();
    std::size_t const count = members.size();
    bool is_plain = true;
    for (std::size_t index = 0; index < count; ++index) {
        std::meta::info const declared = std::meta::dealias(std::meta::type_of(first[index]));
        if (std::meta::is_arithmetic_type(declared) || std::meta::is_enum_type(declared)) continue;
        std::meta::info const bare = ::foundation::reflect::bare_type(declared);
        bool const is_reference = std::meta::is_reference_type(declared);
        parts.holds_bytes = parts.holds_bytes || is_byte_storage_(bare);
        parts.holds_raw_words = parts.holds_raw_words || (!is_reference && holds_raw_words_(bare));
        if (is_leaf_(bare) && !is_reference) continue;
        bool const is_const = std::meta::is_const_type(std::meta::remove_reference(declared));
        unsigned char facts = is_const ? bit_of_(PartFact::was_const) : 0;
        if (is_reference) {
            facts = static_cast<unsigned char>(facts | bit_of_(PartFact::was_reference));
            list.push(bare, std::meta::info{}, facts);
            is_plain = false;
            continue;
        }
        if (std::meta::is_mutable_member(first[index])) {
            facts = static_cast<unsigned char>(facts | bit_of_(PartFact::is_mutable));
        }
        is_plain = list_held_(list, bare, facts) && is_plain;
    }
    return is_plain;
}

// Stops the build with the refusal of the variable template for the class.
consteval void stop_at_family_base_(std::meta::info refusal, std::meta::info type) {
    std::meta::info const arguments[] = {type};
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(refusal, arguments)));
}

// Adds each member class of the family that the class states to the list
// (family_base).  A reference, a pointer or a borrow of the base can name an
// object of each member class, so a walk that reaches the base reaches the
// parts of each one, in the place and with the const of the base: the part
// has no fact.  The part has no kept parts either: the walk opens the member
// class itself, so the kept parts of the base wait on no kept parts of a
// member class, whose kept parts list the base.  The read takes the public
// alias that the class itself declares, so an alias that a derived class
// inherits states no family of it.  The doors of foundation/core/ClassFamily.h
// read the same alias from outside the class, so it is public there too.  A
// statement that the read cannot take, and a member class that is not complete
// at the read, stop the build.  Complexity: linear in the members of the class
// and in the rows of its statement.
template <std::size_t Room>
consteval void list_family_members_(PartList<Room>& list, std::meta::info type) {
    std::meta::info const alias =
        ::foundation::reflect::member_named_in(type, std::meta::access_context::unprivileged(), "class_family");
    bool const has_alias = alias != std::meta::info{} && std::meta::is_type_alias(alias);
    std::meta::info const statement = has_alias ? std::meta::dealias(alias) : std::meta::info{};
    if (!has_alias || !std::meta::has_template_arguments(statement)
        || std::meta::template_of(statement) != ^^ClassFamily) {
        stop_at_family_base_(^^refuses_unread_family_statement_v, type);
        return;
    }
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(statement);
    for (std::size_t index = 2; index < arguments.size(); ++index) {
        std::meta::info const row = std::meta::dealias(arguments[index]);
        if (!std::meta::has_template_arguments(row) || std::meta::template_of(row) != ^^family_member) {
            stop_at_family_base_(^^refuses_unread_family_statement_v, type);
            return;
        }
        std::meta::info const member = std::meta::dealias(std::meta::template_arguments_of(row)[1]);
        if (!std::meta::is_class_type(member) || !std::meta::is_complete_type(member)) {
            stop_at_family_base_(^^refuses_family_read_before_its_members_v, type);
            return;
        }
        if (member == type || !std::meta::is_base_of_type(type, member)) {
            stop_at_family_base_(^^refuses_unread_family_statement_v, type);
            return;
        }
        list.push(member, std::meta::info{}, 0);
    }
}

// The brands that a value of one class holds, one bit each, for the member
// check of a named class (check_member_brands_): an epoch brand, an arena of a
// member tag that the value holds as an owner, a scope brand and a fresh
// brand.
enum class HeldBrand : unsigned char {
    epoch = 1,
    member_arena = 2,
    scope = 4,
    fresh = 8,
};

[[nodiscard]] consteval unsigned char bit_of_(HeldBrand brand) { return static_cast<unsigned char>(brand); }

// True for an epoch brand: a class with the mark epoch_brand of
// foundation/Brand.h, the class template EpochOf of
// foundation/core/BumpArena.h.  A specialization of a defined template shows
// the mark of its template also when no code instantiates it.
[[nodiscard]] consteval bool is_epoch_brand_(std::meta::info type) {
    return std::meta::is_class_type(type)
        && ::foundation::reflect::carries_annotation(type, ^^::foundation::brand::epoch_brand);
}

// The epoch brand that the class states as its member brand_type, also
// through a public base: the class is a carrier of that brand.  Null for each
// other class, and for a class that is not complete at the first read, which
// the read does not complete.
template <class Class>
consteval std::meta::info read_named_epoch_brand_() {
    if constexpr (std::meta::is_complete_type(^^Class)) {
        if constexpr (requires { typename Class::brand_type; }) {
            std::meta::info const brand = std::meta::dealias(std::meta::remove_cv(^^typename Class::brand_type));
            if (is_epoch_brand_(brand)) return brand;
        }
    }
    return std::meta::info{};
}

template <class Class>
inline constexpr std::meta::info named_epoch_brand_v = read_named_epoch_brand_<Class>();

// The epoch brand that the class names as its member brand_type.
[[nodiscard]] consteval std::meta::info named_epoch_brand_of_(std::meta::info type) {
    std::meta::info const arguments[] = {type};
    return std::meta::extract<std::meta::info>(std::meta::substitute(^^named_epoch_brand_v, arguments));
}

// True for a class whose members the read of the brands of a value walks: a
// class with no name, such as a closure, or a class inside a function body.
[[nodiscard]] consteval bool walks_fields_of_(std::meta::info type) {
    if (!std::meta::has_identifier(type)) return true;
    std::meta::info scope = type;
    while (std::meta::has_parent(scope)) {
        scope = std::meta::parent_of(scope);
        if (std::meta::is_function(scope)) return true;
        if (std::meta::is_namespace(scope)) return false;
    }
    return false;
}

// The depth of the walk of the epoch brands of a type.  A deeper type holds no
// brand for the walk.
inline constexpr int brand_walk_depth = 64;

// Adds each epoch brand that a value of the type holds to the list, one time
// each: an epoch brand, a brand in a type argument at each depth, through a
// reference, a pointer and an array, the brand that a carrier names, and a
// brand in a field of a closure or of a class inside a function body.  seen
// holds each class that the walk entered.  Complexity: linear in the distinct
// classes of the walk, each with its type arguments and the fields that it
// walks.
consteval void collect_epoch_brands_(std::meta::info spelled, ::foundation::reflect::TypeNodeList& brands,
                                     ::foundation::reflect::TypeNodeList& seen, int depth) {
    std::meta::info type = std::meta::dealias(std::meta::remove_cvref(std::meta::dealias(spelled)));
    while (std::meta::is_pointer_type(type) || std::meta::is_array_type(type)) {
        type = std::meta::is_pointer_type(type) ? std::meta::remove_pointer(type) : std::meta::remove_all_extents(type);
        type = std::meta::dealias(std::meta::remove_cv(type));
    }
    if (depth > brand_walk_depth || !std::meta::is_class_type(type)) return;
    if (is_epoch_brand_(type)) {
        for (::foundation::reflect::TypeNode const& brand : brands) {
            if (brand.type == type) return;
        }
        brands.push_back(::foundation::reflect::TypeNode{type});
        return;
    }
    for (::foundation::reflect::TypeNode const& entered : seen) {
        if (entered.type == type) return;
    }
    seen.push_back(::foundation::reflect::TypeNode{type});
    if (std::meta::has_template_arguments(type)) {
        std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(type);
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            if (std::meta::is_type(arguments[index])) collect_epoch_brands_(arguments[index], brands, seen, depth + 1);
        }
    }
    std::meta::info const named = named_epoch_brand_of_(type);
    if (named != std::meta::info{}) collect_epoch_brands_(named, brands, seen, depth + 1);
    if (!walks_fields_of_(type) || !std::meta::is_complete_type(type)) return;
    std::vector<std::meta::info> const fields =
        std::meta::nonstatic_data_members_of(type, std::meta::access_context::unchecked());
    for (std::size_t index = 0; index < fields.size(); ++index) {
        collect_epoch_brands_(std::meta::type_of(fields[index]), brands, seen, depth + 1);
    }
}

// True for a borrow class: a class that states refers{}, refers_unique{} or
// refers_deep{} of foundation/Transfer.h.
[[nodiscard]] consteval bool states_borrow_(std::vector<std::meta::info> const& annotations) {
    namespace tr = ::foundation::transfer;
    for (std::size_t index = 0; index < annotations.size(); ++index) {
        std::meta::info const mark = std::meta::dealias(std::meta::remove_cv(std::meta::type_of(annotations[index])));
        if (mark == ^^tr::refers || mark == ^^tr::refers_unique || mark == ^^tr::refers_deep) return true;
    }
    return false;
}

// The member tag of an owner of a member tag: a class with the mark
// branded_arena of foundation/Brand.h and a type argument with the mark
// arena_member_brand, such as the first argument of an arena and the brand of
// a SlotMap.  The first such argument is the tag.  Null for each other class.
[[nodiscard]] consteval std::meta::info member_arena_tag_(std::meta::info type) {
    if (!std::meta::has_template_arguments(type)
        || !::foundation::reflect::carries_annotation(type, ^^::foundation::brand::branded_arena)) {
        return std::meta::info{};
    }
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(type);
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        if (!std::meta::is_type(arguments[index])) continue;
        std::meta::info const tag = std::meta::dealias(std::meta::remove_cv(arguments[index]));
        if (std::meta::is_class_type(tag)
            && ::foundation::reflect::carries_annotation(tag, ^^::foundation::brand::arena_member_brand)) {
            return tag;
        }
    }
    return std::meta::info{};
}

// The class that a value of the part holds by value: the element of an array,
// with its const and its volatile removed.  Null for a reference, a pointer
// and each type that is no class.
[[nodiscard]] consteval std::meta::info held_class_(std::meta::info spelled) {
    std::meta::info const type =
        std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(std::meta::dealias(spelled))));
    return std::meta::is_class_type(type) ? type : std::meta::info{};
}

// The class that a value of the part names at its end: the part with each
// reference, pointer and array removed, with its const and its volatile
// removed.  Null for each type that is no class or union.
[[nodiscard]] consteval std::meta::info named_class_(std::meta::info spelled) {
    std::meta::info type = std::meta::dealias(std::meta::remove_cvref(std::meta::dealias(spelled)));
    while (std::meta::is_pointer_type(type) || std::meta::is_array_type(type)) {
        type = std::meta::is_pointer_type(type) ? std::meta::remove_pointer(type) : std::meta::remove_all_extents(type);
        type = std::meta::dealias(std::meta::remove_cv(type));
    }
    return is_class_or_union_(type) ? type : std::meta::info{};
}

template <class Class>
consteval unsigned char read_held_brands_();

// The kept answer of the brands that a value of one class holds.
template <class Class>
inline constexpr unsigned char held_brands_v = read_held_brands_<Class>();

// The classes that a pointer to a class that holds a brand converts to, and a
// pointer to no other class: a brand of each kind, an epoch brand, and an arena
// of a member tag by value.
struct HeldBrandTest final {
    template <class Class>
        requires(held_brands_v<Class> != 0)
    consteval HeldBrandTest(Class*) noexcept {}
};

struct HeldEpochTest final {
    template <class Class>
        requires((held_brands_v<Class> & bit_of_(HeldBrand::epoch)) != 0)
    consteval HeldEpochTest(Class*) noexcept {}
};

struct HeldMemberArenaTest final {
    template <class Class>
        requires((held_brands_v<Class> & bit_of_(HeldBrand::member_arena)) != 0)
    consteval HeldMemberArenaTest(Class*) noexcept {}
};

// True when a value of the class holds a brand that the test reads.
[[nodiscard]] consteval bool holds_brand_(std::meta::info type, std::meta::info test) {
    return std::meta::is_convertible_type(std::meta::add_pointer(type), test);
}

// The brands that a value of the class holds.  An epoch brand as for
// collect_epoch_brands_.  An arena of a member tag that the value holds as an
// owner: the class itself, and a type argument of a class that states no
// borrow, at each depth, such as the payload of an Option or of a Box.  A
// reference, a pointer and a borrow name an arena that a different object
// holds.  A scope brand as for is_scope_brand_, and a fresh brand as for
// is_fresh_brand_.  A class that is not complete
// at the first read holds the brands of its type arguments alone.  The reads
// of the type arguments ask the kept answers of their classes.  The fields of
// a closure and of a class inside a function body take the walk of
// collect_epoch_brands_, which asks no kept answer, so no kept answer waits on
// itself.  Complexity: linear in the type arguments of the class.
template <class Class>
consteval unsigned char read_held_brands_() {
    constexpr std::meta::info type = ^^Class;
    unsigned char bits = is_scope_brand_(type) ? bit_of_(HeldBrand::scope) : 0;
    if (is_fresh_brand_(type)) bits = static_cast<unsigned char>(bits | bit_of_(HeldBrand::fresh));
    if (is_epoch_brand_(type)) return static_cast<unsigned char>(bits | bit_of_(HeldBrand::epoch));
    if (named_epoch_brand_v<Class> != std::meta::info{}) {
        bits = static_cast<unsigned char>(bits | bit_of_(HeldBrand::epoch));
    }
    if (std::meta::has_template_arguments(type)) {
        if (member_arena_tag_(type) != std::meta::info{}) {
            bits = static_cast<unsigned char>(bits | bit_of_(HeldBrand::member_arena));
        }
        bool const holds_arguments = !states_borrow_(std::meta::annotations_of(type));
        std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(type);
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            if (!std::meta::is_type(arguments[index])) continue;
            std::meta::info const named = named_class_(arguments[index]);
            if (named != std::meta::info{} && holds_brand_(named, ^^HeldEpochTest)) {
                bits = static_cast<unsigned char>(bits | bit_of_(HeldBrand::epoch));
            }
            std::meta::info const held = held_class_(arguments[index]);
            if (holds_arguments && held != std::meta::info{} && !std::meta::is_reference_type(arguments[index])
                && holds_brand_(held, ^^HeldMemberArenaTest)) {
                bits = static_cast<unsigned char>(bits | bit_of_(HeldBrand::member_arena));
            }
        }
    } else if (walks_fields_of_(type) && std::meta::is_complete_type(type)) {
        ::foundation::reflect::TypeNodeList brands;
        ::foundation::reflect::TypeNodeList seen;
        collect_epoch_brands_(type, brands, seen, 0);
        if (!brands.empty()) bits = static_cast<unsigned char>(bits | bit_of_(HeldBrand::epoch));
    }
    return bits;
}

// The first arena of a member tag that a value of the part holds as an owner
// (read_held_brands_), or null.  Complexity: linear in the type arguments at
// each depth that holds such an arena.
[[nodiscard]] consteval std::meta::info held_member_arena_(std::meta::info spelled) {
    if (std::meta::is_reference_type(std::meta::dealias(spelled))) return std::meta::info{};
    std::meta::info const type = held_class_(spelled);
    if (type == std::meta::info{} || !holds_brand_(type, ^^HeldMemberArenaTest)) return std::meta::info{};
    if (member_arena_tag_(type) != std::meta::info{}) return type;
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(type);
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        if (!std::meta::is_type(arguments[index])) continue;
        std::meta::info const arena = held_member_arena_(arguments[index]);
        if (arena != std::meta::info{}) return arena;
    }
    return std::meta::info{};
}

// True when the class is a cell of one value that only a proof reaches: it
// states synchronized{} of foundation/Transfer.h, each of its bases is an
// empty class, such as Pinned of foundation/Pinned.h, and it has exactly one
// non-static data member, which is not a reference.  The check of the
// statement of synchronized{} proves that each door of a class with a plain
// private part takes a proof of the class (the doors of a synchronized class
// of foundation/Transfer.h).  So such a cell holds its value in its own
// bytes, and each door of it takes the proof of its owner thread, as
// ProofCell of fixy/handle/ProofCell.h does.  The member check of a class
// reads a member of such a cell as its value (proof_cell_value_), and the
// rule brand-arena-member of the quarantine plugin reads it the same way.
[[nodiscard]] consteval bool holds_one_proven_value_(std::meta::info named) {
    std::meta::info const type = std::meta::dealias(std::meta::remove_cv(named));
    if (!std::meta::is_class_type(type) || !std::meta::is_complete_type(type)) return false;
    if (!::foundation::reflect::carries_annotation(type, ^^::foundation::transfer::synchronized)) return false;
    std::meta::access_context const unchecked = std::meta::access_context::unchecked();
    std::vector<std::meta::info> const bases = std::meta::bases_of(type, unchecked);
    for (std::size_t index = 0; index < bases.size(); ++index) {
        if (!std::meta::is_empty_type(std::meta::type_of(bases[index]))) return false;
    }
    std::vector<std::meta::info> const members = std::meta::nonstatic_data_members_of(type, unchecked);
    return members.size() == 1 && !std::meta::is_reference_type(std::meta::type_of(members[0]));
}

// The type of the value of a cell of one proven value (holds_one_proven_value_),
// or the declared type itself for each other type.  The read runs the check of
// the statement of synchronized{} of the cell (is_synchronized of
// foundation/Transfer.h), so a cell whose door takes no proof stops the build
// with the message of that check.
[[nodiscard]] consteval std::meta::info proof_cell_value_(std::meta::info declared) {
    std::meta::info const type = std::meta::dealias(std::meta::remove_cv(declared));
    if (!holds_one_proven_value_(type) || !::foundation::transfer::is_synchronized(type)) return declared;
    std::meta::access_context const unchecked = std::meta::access_context::unchecked();
    return std::meta::dealias(std::meta::type_of(std::meta::nonstatic_data_members_of(type, unchecked)[0]));
}

// The refusals of the member check of a named class.  The check reads a
// specialization of a variable below, which stops the build.  The two messages
// of each give the rule and the member.
//
// A carrier of an epoch brand, a class that names the brand as its member
// brand_type, holds the brand.  So a member whose type is a carrier stops the
// build in a class that does not name the same brand, as the kind
// epoch-member of the quarantine plugin reads it.
template <std::meta::info Member>
consteval bool refuse_epoch_member_() {
    static_assert(Member == std::meta::info{},
                  "brand: a member of this class holds an epoch brand (EpochOf of foundation/alloc/EpochArena.h), and "
                  "the class does not name that brand as its member brand_type.  The end of an epoch ends each byte of "
                  "the brand, so the member would outlive them: keep the value inside the body of with_epoch, or state "
                  "using brand_type = the brand in the class or a public base.  The next message names the member");
    static_assert(Member == std::meta::info{}, std::meta::display_string_of(Member));
    return false;
}

template <std::meta::info Member>
inline constexpr bool epoch_member_refusal_ = refuse_epoch_member_<Member>();

template <std::meta::info Member>
consteval bool refuse_wrapped_arena_member_() {
    static_assert(Member == std::meta::info{},
                  "brand: a member of this class holds an arena of a member tag inside a different type, such as an "
                  "Option, a Box or an array of it.  The member tag names the one arena that the class holds as a "
                  "member of the arena type itself (arena_member_brand of foundation/Brand.h): hold the arena as the "
                  "member, or give the arena a family tag.  The next message names the member");
    static_assert(Member == std::meta::info{}, std::meta::display_string_of(Member));
    return false;
}

template <std::meta::info Member>
inline constexpr bool wrapped_arena_member_refusal_ = refuse_wrapped_arena_member_<Member>();

template <std::meta::info Member>
consteval bool refuse_foreign_arena_tag_() {
    static_assert(Member == std::meta::info{},
                  "brand: a member of this class is an arena of a member tag that is no nested class of the class.  A "
                  "member tag names the one arena of the class that nests it (arena_member_brand of "
                  "foundation/Brand.h): declare the tag inside this class, or give the arena a family tag.  The next "
                  "message names the member");
    static_assert(Member == std::meta::info{}, std::meta::display_string_of(Member));
    return false;
}

template <std::meta::info Member>
inline constexpr bool foreign_arena_tag_refusal_ = refuse_foreign_arena_tag_<Member>();

template <std::meta::info Member>
consteval bool refuse_second_arena_member_() {
    static_assert(Member == std::meta::info{},
                  "brand: two members of this class hold an arena of one member tag, so the two arenas share the "
                  "brand, and a Ref of one fits a field that names the other (arena_member_brand of "
                  "foundation/Brand.h): give each arena its own nested member tag.  The next message names the second "
                  "member");
    static_assert(Member == std::meta::info{}, std::meta::display_string_of(Member));
    return false;
}

template <std::meta::info Member>
inline constexpr bool second_arena_member_refusal_ = refuse_second_arena_member_<Member>();

template <std::meta::info Tag>
consteval bool refuse_unnamed_arena_tag_() {
    static_assert(Tag == std::meta::info{},
                  "brand: this class nests a member tag (arena_member_brand of foundation/Brand.h), and no member of "
                  "the class is an arena of the tag.  A member tag names the one arena that the class holds as a "
                  "member: add the member arena, or remove the tag.  The next message names the tag");
    static_assert(Tag == std::meta::info{}, std::meta::display_string_of(Tag));
    return false;
}

template <std::meta::info Tag>
inline constexpr bool unnamed_arena_tag_refusal_ = refuse_unnamed_arena_tag_<Tag>();

template <std::meta::info Member>
consteval bool refuse_scope_member_() {
    static_assert(Member == std::meta::info{},
                  "brand: a member of this named class holds a scope brand (CRUCIBLE_SCOPE_BRAND of "
                  "foundation/Brand.h), such as a borrow of a frame.  A scope brand names one call of its mint, and an "
                  "object of a named class can outlive that call: keep the value a local of the body of the mint.  A "
                  "class that nests in a class template with the brand names no brand itself: write it beside that "
                  "template, as a class template that takes the outer class as its argument.  The next message names "
                  "the member");
    static_assert(Member == std::meta::info{}, std::meta::display_string_of(Member));
    return false;
}

template <std::meta::info Member>
inline constexpr bool scope_member_refusal_ = refuse_scope_member_<Member>();

template <std::meta::info Member>
consteval bool refuse_fresh_member_() {
    static_assert(Member == std::meta::info{},
                  "brand: a member of this named class holds the fresh brand of one mint site (CRUCIBLE_FRESH_BRAND "
                  "of foundation/Brand.h), so the brand leaves the scope of the code that minted it.  Keep the value "
                  "in a local of that code, or make the class a template over the brand.  The next message names the "
                  "member");
    static_assert(Member == std::meta::info{}, std::meta::display_string_of(Member));
    return false;
}

template <std::meta::info Member>
inline constexpr bool fresh_member_refusal_ = refuse_fresh_member_<Member>();

// True for a class nested in a class template specialization, at each depth.
// A fresh brand in a member of such a class can be a type argument of the
// enclosing specialization, which the code that names the specialization
// gives.
[[nodiscard]] consteval bool is_in_specialization_(std::meta::info type) {
    std::meta::info scope = type;
    while (std::meta::has_parent(scope)) {
        scope = std::meta::parent_of(scope);
        if (!std::meta::is_type(scope)) return false;
        if (std::meta::has_template_arguments(scope)) return true;
    }
    return false;
}

// Stops the build with the refusal for the member.
consteval void stop_at_member_(std::meta::info refusal, std::meta::info member) {
    std::meta::info const arguments[] = {std::meta::reflect_constant(member)};
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(refusal, arguments)));
}

// Stops the build when a data member of the named class holds a brand that a
// member of the class cannot hold: a scope brand, a fresh brand when no
// enclosing class is a specialization (is_in_specialization_), an epoch brand
// that the class does not name as its member brand_type, and an arena of a
// member tag that is no member of the arena type itself, whose tag is no
// nested class of the class, or whose tag a second member names.  Each nested
// member tag of the class names one member.  The check reads the members that
// list_parts_ read, one test of a kept answer for each member that names a
// class, and the members of the class for its nested tags.  The kinds
// scope-static, escaped-member, arena-member and epoch-member of the
// quarantine plugin read the rest: a static and a local object, a
// specialization, a class with no name, and a class that no walk reads.
// Complexity: linear in the members of the class, and in the type arguments of
// each member that holds a brand, and in the depth of the enclosing classes.
consteval void check_member_brands_(std::meta::info type, std::vector<std::meta::info> const& members) {
    ::foundation::reflect::TypeNodeList named_tags;
    std::meta::info carried{};
    bool has_carried = false;
    for (std::size_t index = 0; index < members.size(); ++index) {
        std::meta::info const member = members[index];
        std::meta::info const declared = std::meta::dealias(std::meta::type_of(member));
        if (std::meta::is_arithmetic_type(declared) || std::meta::is_enum_type(declared)) continue;
        std::meta::info const named = named_class_(declared);
        if (named == std::meta::info{} || !holds_brand_(named, ^^HeldBrandTest)) continue;
        if (is_scope_brand_(named)) stop_at_member_(^^scope_member_refusal_, member);
        if (is_fresh_brand_(named) && !is_in_specialization_(type)) stop_at_member_(^^fresh_member_refusal_, member);
        if (holds_brand_(named, ^^HeldEpochTest)) {
            if (!has_carried) {
                carried = named_epoch_brand_of_(type);
                has_carried = true;
            }
            ::foundation::reflect::TypeNodeList brands;
            ::foundation::reflect::TypeNodeList seen;
            collect_epoch_brands_(declared, brands, seen, 0);
            for (::foundation::reflect::TypeNode const& brand : brands) {
                if (brand.type != carried) {
                    stop_at_member_(^^epoch_member_refusal_, member);
                    break;
                }
            }
        }
        std::meta::info const arena = held_member_arena_(declared);
        if (arena == std::meta::info{}) continue;
        std::meta::info const tag = member_arena_tag_(arena);
        bool is_named_again = false;
        for (::foundation::reflect::TypeNode const& named_tag : named_tags) {
            is_named_again = is_named_again || named_tag.type == tag;
        }
        // A cell of one proven value holds its value as its one member, so the
        // value of the cell counts as the member (holds_one_proven_value_).
        if (std::meta::dealias(std::meta::remove_cv(proof_cell_value_(declared))) != arena) {
            stop_at_member_(^^wrapped_arena_member_refusal_, member);
        } else if (std::meta::parent_of(tag) != type) {
            stop_at_member_(^^foreign_arena_tag_refusal_, member);
        } else if (is_named_again) {
            stop_at_member_(^^second_arena_member_refusal_, member);
        }
        if (!is_named_again) named_tags.push_back(::foundation::reflect::TypeNode{tag});
    }
    std::vector<std::meta::info> const nested = std::meta::members_of(type, std::meta::access_context::unchecked());
    for (std::size_t index = 0; index < nested.size(); ++index) {
        std::meta::info const tag = nested[index];
        if (!std::meta::is_type(tag) || std::meta::is_type_alias(tag) || !std::meta::is_class_type(tag)) continue;
        if (!::foundation::reflect::carries_annotation(tag, ^^::foundation::brand::arena_member_brand)) continue;
        bool is_named = false;
        for (::foundation::reflect::TypeNode const& named_tag : named_tags) {
            is_named = is_named || named_tag.type == tag;
        }
        if (!is_named) stop_at_member_(^^unnamed_arena_tag_refusal_, tag);
    }
}

// Lists the parts of the class, and reads its facts.  The class is complete.
// For the read of each part, a borrow and an owner that are specializations
// give their arguments and no member, because a walk that asks for their parts
// reads no member of one, and a read of the members of a specialization makes
// the compiler instantiate each member function with a deduced result.  For the
// read of the held parts, each class gives its bases and its members, and no
// argument.  The life of a call gives no argument in each read, as it has no component
// (argument_components_of of foundation/reflect/TypeComponents.h).  Complexity: linear
// in the template arguments, the bases and the members of the class.
template <std::size_t Room, PartRead Read>
consteval void list_parts_(TypeParts& parts, PartList<Room>& list, std::meta::info type) {
    std::meta::access_context const unchecked = std::meta::access_context::unchecked();
    bool const is_specialization = std::meta::has_template_arguments(type);
    constexpr bool lists_held_alone = Read == PartRead::held;
    bool const lists_arguments = is_specialization && !lists_held_alone && !::foundation::reflect::is_call_life(type);
    if (lists_arguments) list_arguments_(parts, list, type);
    parts.member_start = list.size();
    parts.size = list.size();
    read_marks_(parts, type);
    bool const is_any_borrow = parts.is_frame_borrow || parts.is_borrow;
    parts.hides_members = is_any_borrow;
    if (is_specialization && is_any_borrow && !lists_held_alone) return;
    std::vector<std::meta::info> const bases = std::meta::bases_of(type, unchecked);
    read_core_owner_(parts, type, storage_core_state_(bases));
    parts.hides_members = is_any_borrow || parts.is_storage_owner;
    if (is_specialization && parts.is_storage_owner && !lists_held_alone) return;
    std::vector<std::meta::info> const members = std::meta::nonstatic_data_members_of(type, unchecked);
    parts.is_unreadable = shows_no_state_(type, bases, members);
    if (parts.hides_members && !lists_held_alone) return;
    bool const has_plain_bases = list_bases_(list, bases);
    bool const has_plain_members = list_members_(parts, list, members);
    // The read of each part checks the member brands of a named class.  The
    // held read checks them for a borrow and an owner, whose read of each part
    // ends before their members.
    if (!is_specialization && std::meta::has_identifier(type) && (!lists_held_alone || parts.hides_members)) {
        check_member_brands_(type, members);
    }
    if (parts.states_class_family) list_family_members_(list, type);
    for (std::size_t index = 0; index < bases.size() && !parts.holds_raw_words; ++index) {
        parts.holds_raw_words = holds_raw_words_(::foundation::reflect::bare_type(std::meta::type_of(bases[index])));
    }
    // A class that states its ownership, shares, keeps its own borrows or is
    // synchronized by its proof says what its words hold.  Each other class
    // with raw words names each type argument that can hold a value.
    bool const states_its_words =
        parts.is_storage_owner || parts.is_share || parts.keeps_own_borrows || parts.states_synchronized_by_proof;
    if (parts.holds_raw_words && is_specialization && !states_its_words) {
        static_cast<void>(refuse_unstated_raw_words_(type, bases, members));
    }
    parts.size = list.size();
    // A class that states synchronized_by_proof{} is no plain class, so each
    // walk that reaches it runs the check of the mark.
    parts.is_plain = has_plain_bases && has_plain_members && !parts.is_unreadable && !parts.hides_members
                  && (!parts.holds_bytes || parts.argument_count == 0) && !parts.states_synchronized_by_proof
                  && !parts.states_class_family && !parts.states_secret;
}

template <std::size_t Room, PartRead Read>
[[nodiscard]] consteval TypeParts list_type_parts_(std::meta::info type) {
    TypeParts parts{};
    PartList<Room> list{parts.near};
    list_parts_<Room, Read>(parts, list, type);
    if (parts.size > Room) {
        std::meta::info const arguments[] = {type};
        if (parts.size > wide_part_room) {
            static_cast<void>(
                std::meta::extract<bool>(std::meta::substitute(^^refuses_class_of_many_parts_v, arguments)));
        }
        std::meta::info const wide_parts = Read == PartRead::held ? ^^wide_held_parts_v : ^^wide_type_parts_v;
        parts.wide = std::meta::substitute(wide_parts, arguments);
    }
    return parts;
}

template <std::size_t Room, PartRead Read>
[[nodiscard]] consteval PartRows<Room> list_wide_type_parts_(std::meta::info type) {
    TypeParts facts{};
    PartRows<Room> rows{};
    PartList<Room> list{rows};
    list_parts_<Room, Read>(facts, list, type);
    return rows;
}

}  // namespace foundation::core::detail
