#pragma once

// A class family with a tag: a base class, some classes that derive from it,
// and a member of the base that names the class of each object.
//
//   family_base{}                      the mark of the base class of a family
//                                      (foundation/reflect/FamilyStatement.h)
//   ClassFamily<&Base::tag, own, rows...>
//                                      the statement of the family: the
//                                      pointer to the tag member, the tag of an
//                                      object of the base class itself, and
//                                      one row for each member class
//   family_member<tag, Member>         one row: the tag of an object of Member
//   StatesClassFamily<Base>            the base states a family that holds
//   FamilyMemberOf<Member, Base>       Member is a member class of the family
//   try_member<Member>(object)         the object as Member, or no value when
//                                      its tag names a different class
//   expect_member<Member>(object)      the object as Member.  A different tag
//                                      ends the process in each build
//   mint_family_role<Base>(key)        the tag of the class whose build key the
//                                      constructor holds, for the constructor of
//                                      the base (FamilyRole)
//
// Statement
//   The base states the mark family_base{} and, in its own body, after the tag
//   member, the member alias class_family:
//
//     struct [[= ::fixy::family_base{}]] Node {
//         Kind kind;
//         using class_family = ::fixy::ClassFamily<&Node::kind, Kind::leaf,
//                                                  ::fixy::family_member<Kind::sum, Sum>>;
//         explicit Node(ArenaBuildKey<Tag, Node> key) noexcept
//             : kind{::fixy::mint_family_role<Node>(key).tag()} {}
//         Node(::fixy::FamilyRole<Node> role, ArenaBuildKey<Tag, Node> key) noexcept : kind{role.tag()} {}
//     };
//     struct Sum : Node {
//         explicit Sum(ArenaBuildKey<Tag, Sum> key) noexcept
//             : Node{::fixy::mint_family_role<Node>(key), std::move(key).for_base<Node>()} {}
//     };
//
//   The statement holds when the class of the tag member is the base itself,
//   so an alias that a derived class inherits states no family of it.  The tag
//   member is a data member of a scoped or unscoped enumeration, the own tag
//   and each row tag are of that type, and no two of them are equal.  Each row
//   names a class other than the base, and no two rows name one class.  The
//   base states the mark, and it has no copy and no move: a copy of a derived
//   object into a base object would copy a tag that names a class that the
//   copy is not.  Each door and the read of the parts check the statement, and
//   a statement that does not hold refuses each door.
//
// Who writes the tag
//   The two constructors of the base write the tag, and no other code needs
//   to.  The tag comes from the type of the build key of the object, not from a
//   value that a derived class gives: only make of an arena builds a key of a
//   class (ArenaBuildKey of foundation/core/Ref.h), and only for the object
//   that it builds.  So the constructor of each member class takes the role of
//   its own key, a copy of that constructor into a new class takes the tag of
//   the new class, and a class that the statement does not name gets no role.
//   FamilyRole has no copy, no move and no public constructor.  The role
//   constructor of the base takes the role before the key, and make gives the
//   key as the first argument, so no make builds a base object with the role
//   of a member class.  A derived class whose constructor calls the
//   constructor of the base with the key alone gets the own tag of the base,
//   and the doors then give no member class for it.  The routes that stay open
//   are a later write of a tag member that is not const, and a local base
//   object that the constructor of a member class builds with its own role.
//   The statement of the base names the first one at its field.
//
// Door
//   try_member and expect_member read the tag, and then cast the object to
//   the member class inside the base, where the kind downcast of the rule
//   proof-routes reads no cast.  The object of a const base gives a Ref of a
//   const member class.  The Ref has the brand that the member class states
//   (brand_type): the base gives no fresh brand of a caller to a cast object,
//   so a member class with no proven brand statement is refused.  A temporary
//   is refused, because its Ref dangles at the end of the full expression.
//
// Walks
//   A reference, a pointer or a borrow of a base can name an object of each
//   member class.  So the kept parts of a class with the mark list each member
//   class after its own members (list_family_members_ of
//   foundation/core/TypeParts.h), and each walk of a gate reads the parts of
//   each member class where it reaches the base.  The base also moves to a
//   thread, and is read and written there, only as each member class does
//   (rule 9 of foundation/Transfer.h).
//
// Cost
//   The check of a statement is one variable template for each base in a
//   unit: a fold over the rows, and one read of the annotations of the base.
//   A call of a door is one instance of a function template, which compiles to
//   one load of the tag, one compare with a constant and the cast.

#include <foundation/Brand.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/TypeParts.h>
#include <foundation/reflect/Annotation.h>

#include <cstddef>
#include <meta>
#include <type_traits>

namespace foundation::core {

namespace detail {

// The parts of a pointer to a data member: its class and the type of the
// member.  Each other type is no pointer to a data member.
template <class Pointer>
struct tag_member_reading final {
    static constexpr bool is_data_member = false;
};

template <class Class, class Member>
struct tag_member_reading<Member Class::*> final {
    static constexpr bool is_data_member = !std::is_function_v<Member>;
    using class_type = Class;
    using tag_type = std::remove_cv_t<Member>;
};

// The parts of one row of a statement.
template <class Row>
struct family_row_reading final {
    static constexpr bool is_row = false;
};

template <auto Tag, class Member>
struct family_row_reading<family_member<Tag, Member>> final {
    static constexpr bool is_row = true;
    using member_type = Member;
    using tag_type = std::remove_cv_t<decltype(Tag)>;
    static constexpr tag_type tag = Tag;
};

// The parts of a statement, and its check for one base.
template <class Statement>
struct family_statement_reading final {
    static constexpr bool is_statement = false;
};

template <auto TagMember, auto OwnTag, class... Rows>
struct family_statement_reading<ClassFamily<TagMember, OwnTag, Rows...>> final {
    static constexpr bool is_statement = true;
    using tag_member = tag_member_reading<std::remove_cv_t<decltype(TagMember)>>;

    // The pointer to the tag member.  A function and no static data member, so
    // a unit with a family of internal linkage that reads no tag gets no
    // warning of an unused variable.
    [[nodiscard]] static consteval auto tag_pointer() { return TagMember; }

    // The count of the rows that name the class.
    template <class Member>
    static constexpr std::size_t rows_of =
        (std::size_t{0} + ... + std::size_t{std::is_same_v<typename family_row_reading<Rows>::member_type, Member>});

    // True when the rows are rows of one tag type, with no two equal tags and
    // no two rows of one class, and no row names the base.  Complexity:
    // quadratic in the rows, at compile time only.
    template <class Base, class Tag>
    [[nodiscard]] static consteval bool has_distinct_rows() {
        if constexpr (!(family_row_reading<Rows>::is_row && ...)) {
            return false;
        } else if constexpr (!(std::is_same_v<typename family_row_reading<Rows>::tag_type, Tag> && ...)) {
            return false;
        } else if constexpr (!(std::is_class_v<typename family_row_reading<Rows>::member_type> && ...)
                             || rows_of<Base> != 0
                             || !((rows_of<typename family_row_reading<Rows>::member_type> == 1) && ...)) {
            return false;
        } else {
            constexpr std::size_t count = sizeof...(Rows) + 1;
            Tag const tags[count] = {OwnTag, family_row_reading<Rows>::tag...};
            for (std::size_t first = 0; first < count; ++first) {
                for (std::size_t second = first + 1; second < count; ++second) {
                    if (tags[first] == tags[second]) return false;
                }
            }
            return true;
        }
    }

    // True when the statement holds for the base (the statement of the head
    // comment of this header).  The base is complete.
    template <class Base>
    [[nodiscard]] static consteval bool holds_for() {
        if constexpr (!tag_member::is_data_member) {
            return false;
        } else if constexpr (!std::is_same_v<typename tag_member::class_type, Base>) {
            return false;
        } else if constexpr (!std::is_enum_v<typename tag_member::tag_type>
                             || !std::is_same_v<std::remove_cv_t<decltype(OwnTag)>, typename tag_member::tag_type>) {
            return false;
        } else {
            return has_distinct_rows<Base, typename tag_member::tag_type>();
        }
    }

    // True when a row names the member class.
    template <class Member>
    static constexpr bool names_member = rows_of<Member> != 0;

    // The tag of the row of the member class, which a row names.  Complexity:
    // linear in the rows, at compile time only.
    template <class Member>
    [[nodiscard]] static consteval typename tag_member::tag_type tag_of() {
        bool const names[] = {false, std::is_same_v<typename family_row_reading<Rows>::member_type, Member>...};
        typename tag_member::tag_type const tags[] = {OwnTag, family_row_reading<Rows>::tag...};
        for (std::size_t index = 1; index < sizeof...(Rows) + 1; ++index) {
            if (names[index]) return tags[index];
        }
        return OwnTag;
    }
};

// The check of the statement of one base.  The base states the mark of its
// own, and it has no copy and no move.
template <class Base>
[[nodiscard]] consteval bool reads_class_family_() {
    if constexpr (!std::is_class_v<Base> || std::is_const_v<Base> || std::is_volatile_v<Base>) {
        return false;
    } else if constexpr (!requires { typename Base::class_family; }) {
        return false;
    } else if constexpr (!family_statement_reading<typename Base::class_family>::is_statement) {
        return false;
    } else if constexpr (std::is_copy_constructible_v<Base> || std::is_move_constructible_v<Base>) {
        return false;
    } else {
        return family_statement_reading<typename Base::class_family>::template holds_for<Base>()
            && ::foundation::reflect::carries_annotation(^^Base, ^^family_base);
    }
}

// The kept check of the statement of one base, one time in each unit.
template <class Base>
inline constexpr bool states_class_family_v = reads_class_family_<Base>();

// The statement of a base whose check holds.
template <class Base>
using family_statement_t = family_statement_reading<typename Base::class_family>;

// The brand of the door: a class that no Ref of a caller holds.  A member
// class whose brand statement does not depend on it states a proven brand.
struct FamilyDoorBrand final {};

}  // namespace detail

// A base class whose statement of a class family holds.
template <class Base>
concept StatesClassFamily = detail::states_class_family_v<Base>;

// A member class of the family of the base: a row of the statement names it,
// it derives from the base, and it states a proven brand, so the Ref of the
// door has the brand of the object.
template <class Member, class Base>
concept FamilyMemberOf =
    StatesClassFamily<Base> && detail::family_statement_t<Base>::template names_member<Member>
    && std::is_base_of_v<Base, Member> && ::foundation::brand::HasBrand<Member>
    && std::is_same_v<carrier_brand_t<Member, detail::FamilyDoorBrand>, ::foundation::brand::brand_of_t<Member>>;

// The class of an object of the family that a constructor builds: the base
// itself, or a member class that derives from it.  The pack is empty: it takes
// each explicit template argument after the base, so no caller names the class
// of the key.
template <class Member, class Base, class... Refused>
concept FamilyRoleKey =
    (sizeof...(Refused) == 0) && StatesClassFamily<Base>
    && (std::is_same_v<Member, Base>
        || (detail::family_statement_t<Base>::template names_member<Member> && std::is_base_of_v<Base, Member>));

template <class Base>
class FamilyRole;

// The role of the class whose build key the constructor holds: the tag of an
// object of that class in the family of the base.  The mint reads only the
// type of the key.  The key stays with the constructor, which gives it to the
// base with for_base after the mint.
template <class Base, class... Refused, class Tag, class Member>
    requires FamilyRoleKey<Member, Base, Refused...>
[[nodiscard]] constexpr FamilyRole<Base> mint_family_role(ArenaBuildKey<Tag, Member> const& key) noexcept;

// The tag of an object of one class of the family of the base, for the
// constructor of the base.  Only mint_family_role makes one.  A role has no
// copy and no move, so the constructor of the base takes it in its place.
template <class Base>
class [[nodiscard]] FamilyRole final {
    template <class OtherBase, class... Refused, class Tag, class Member>
        requires FamilyRoleKey<Member, OtherBase, Refused...>
    friend constexpr auto ::foundation::core::mint_family_role(ArenaBuildKey<Tag, Member> const& key) noexcept
        -> FamilyRole<OtherBase>;

    using tag_type = typename detail::family_statement_t<Base>::tag_member::tag_type;

    constexpr explicit FamilyRole(tag_type tag) noexcept : tag_{tag} {}

    tag_type tag_{};

public:
    FamilyRole(FamilyRole const&) =
        delete("a role is for one build: the constructor of the base takes it in its place");
    FamilyRole(FamilyRole&&) = delete("a role is for one build: the constructor of the base takes it in its place");
    FamilyRole& operator=(FamilyRole const&) = delete("a role is for one build");
    FamilyRole& operator=(FamilyRole&&) = delete("a role is for one build");
    // User-provided, so std::bit_cast builds no role.
    constexpr ~FamilyRole() noexcept {}

    // The tag of the class of the object.
    [[nodiscard]] constexpr tag_type tag() const noexcept { return tag_; }
};

template <class Base, class... Refused, class Tag, class Member>
    requires FamilyRoleKey<Member, Base, Refused...>
[[nodiscard]] constexpr FamilyRole<Base> mint_family_role(ArenaBuildKey<Tag, Member> const& /*key*/) noexcept {
    // No row names the base, so the base takes the own tag.
    return FamilyRole<Base>{detail::family_statement_t<Base>::template tag_of<Member>()};
}

// The class of the Ref of a door: the member class, const for a const object.
template <class Member, class Object>
using family_target_t = std::conditional_t<std::is_const_v<Object>, Member const, Member>;

// The object as the member class, or no value when its tag names a different
// class.  Complexity: one load and one compare.
template <class Member, class Object>
    requires FamilyMemberOf<Member, std::remove_const_t<Object>>
[[nodiscard]] constexpr Option<Ref<family_target_t<Member, Object>, ::foundation::brand::brand_of_t<Member>>>
try_member(Object& object) noexcept {
    using Statement = detail::family_statement_t<std::remove_const_t<Object>>;
    if (object.*Statement::tag_pointer() != Statement::template tag_of<Member>()) return none;
    return some(to(static_cast<family_target_t<Member, Object>&>(object)));
}

template <class Member, class Object>
    requires(!std::is_lvalue_reference_v<Object>)
void try_member(Object&& object) = delete("a Ref of a member of a temporary dangles at the end of the full expression");

// The object as the member class, for a caller that read the tag before.  A
// different tag ends the process in each build.  The test is a fatal invariant
// and not a precondition: GCC folds it after a switch on the same tag, and it
// keeps the test of a contract check there.  The invariant also tests the tag
// in a unit on the ignore semantic.  Complexity: one load and one compare.
template <class Member, class Object>
    requires FamilyMemberOf<Member, std::remove_const_t<Object>>
[[nodiscard]] constexpr Ref<family_target_t<Member, Object>, ::foundation::brand::brand_of_t<Member>>
expect_member(Object& object) noexcept {
    using Statement = detail::family_statement_t<std::remove_const_t<Object>>;
    bool const has_tag_of_member = object.*Statement::tag_pointer() == Statement::template tag_of<Member>();
    CRUCIBLE_FATAL_INVARIANT(has_tag_of_member);
    return to(static_cast<family_target_t<Member, Object>&>(object));
}

template <class Member, class Object>
    requires(!std::is_lvalue_reference_v<Object>)
void expect_member(Object&& object) =
    delete("a Ref of a member of a temporary dangles at the end of the full expression");

namespace class_family_witness {

// A base with a statement of a family, which the witness row of FamilyRole in
// utils/rule-table.txt names.  No code builds one.  It is outside a detail
// namespace, so the witness fixture of the row uses no detail name.
enum class WitnessKind : unsigned char {
    base,
    member,
};

struct WitnessMember;

class WitnessBase {
    // No code reads the tag of the witness, so the member is private.
    WitnessKind kind{};

public:
    WitnessBase(WitnessBase const&) = delete("the witness base is a family base, which does not copy");
    // User-provided, because GCC counts a class whose copy is deleted as
    // trivially copyable, and a bit_cast could then build one.
    constexpr ~WitnessBase() {}
    using class_family =
        ClassFamily<&WitnessBase::kind, WitnessKind::base, family_member<WitnessKind::member, WitnessMember>>;
};

}  // namespace class_family_witness

}  // namespace foundation::core
