// The compile-time checks of foundation/core/ClassFamily.h.

#include <foundation/core/ClassFamily.h>

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>

#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::class_family_checks {

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};

enum class ShapeKind : std::uint8_t {
    leaf,
    sum,
    product,
};

// A class that only a member class of the family holds.  A gate that looks
// for a writer of it reads the member class.
struct Needle final {
    int value = 0;
};

struct Sum;
struct Product;

// The base of a family of two member classes.  A bare shape is a leaf.
struct[[= family_base{}]] Shape {
    using brand_type = Family;

    explicit constexpr Shape(ArenaBuildKey<Family, Shape> key) noexcept : kind{mint_family_role<Shape>(key).tag()} {}
    constexpr Shape(FamilyRole<Shape> role, ArenaBuildKey<Family, Shape> /*key*/) noexcept : kind{role.tag()} {}
    Shape(Shape const&) = delete("a shape stays in its arena");
    Shape(Shape&&) = delete("a shape stays in its arena");

    ShapeKind kind{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    using class_family = ClassFamily<&Shape::kind, ShapeKind::leaf, family_member<ShapeKind::sum, Sum>,
                                     family_member<ShapeKind::product, Product>>;
};

struct Sum : Shape {
    explicit constexpr Sum(ArenaBuildKey<Family, Sum> key) noexcept
        : Shape{mint_family_role<Shape>(key), std::move(key).for_base<Shape>()} {}
    Needle needle{};
};

struct Product : Shape {
    explicit constexpr Product(ArenaBuildKey<Family, Product> key) noexcept
        : Shape{mint_family_role<Shape>(key), std::move(key).for_base<Shape>()} {}
    int factor = 0;
};

// A class of the base that no row names.  No code builds one.
struct Stray : Shape {
    int extra = 0;
};

// The base states a family, and each class of a row is a member of it.  A
// derived class inherits the alias, and states no family of its own.
static_assert(StatesClassFamily<Shape>);
static_assert(!StatesClassFamily<Sum> && !StatesClassFamily<Product> && !StatesClassFamily<Shape const>);
static_assert(FamilyMemberOf<Sum, Shape> && FamilyMemberOf<Product, Shape>);
static_assert(!FamilyMemberOf<Shape, Shape> && !FamilyMemberOf<Stray, Shape> && !FamilyMemberOf<Sum const, Shape>);
static_assert(!FamilyMemberOf<Sum, Sum> && !FamilyMemberOf<Needle, Shape>);

// The role of a key: the base and each member class, and no other class.
static_assert(FamilyRoleKey<Shape, Shape> && FamilyRoleKey<Sum, Shape> && FamilyRoleKey<Product, Shape>);
static_assert(!FamilyRoleKey<Stray, Shape> && !FamilyRoleKey<Needle, Shape> && !FamilyRoleKey<Sum, Shape, Sum>);
static_assert(!FamilyRoleKey<Sum, Sum>);
static_assert(family_statement_t<Shape>::tag_of<Shape>() == ShapeKind::leaf);
static_assert(family_statement_t<Shape>::tag_of<Sum>() == ShapeKind::sum);
static_assert(family_statement_t<Shape>::tag_of<Product>() == ShapeKind::product);

// A role has no copy, no move and no public constructor, so no code keeps one
// or makes one with a tag of its choice.
static_assert(!std::is_copy_constructible_v<FamilyRole<Shape>> && !std::is_move_constructible_v<FamilyRole<Shape>>);
static_assert(!std::is_constructible_v<FamilyRole<Shape>, ShapeKind>);
static_assert(!std::is_trivially_copyable_v<FamilyRole<Shape>>);

// The doors give a Ref of the brand of the member class, const for a const
// object, and refuse a temporary.
static_assert(std::is_same_v<decltype(try_member<Sum>(std::declval<Shape&>())), Option<Ref<Sum, Family>>>);
static_assert(std::is_same_v<decltype(try_member<Sum>(std::declval<Shape const&>())), Option<Ref<Sum const, Family>>>);
static_assert(std::is_same_v<decltype(expect_member<Product>(std::declval<Shape&>())), Ref<Product, Family>>);
static_assert(
    std::is_same_v<decltype(expect_member<Product>(std::declval<Shape const&>())), Ref<Product const, Family>>);
template <class Member, class Object>
inline constexpr bool opens_try = requires(Object&& object) { try_member<Member>(std::forward<Object>(object)); };
template <class Member, class Object>
inline constexpr bool opens_expect = requires(Object&& object) { expect_member<Member>(std::forward<Object>(object)); };
static_assert(opens_try<Sum, Shape&> && opens_try<Sum, Shape const&> && opens_expect<Sum, Shape&>);
static_assert(!opens_try<Sum, Shape> && !opens_try<Sum, Shape const> && !opens_expect<Sum, Shape>);
static_assert(!opens_try<Stray, Shape&> && !opens_expect<Stray, Shape&> && !opens_try<Shape, Shape&>);

// A member class that states the brand of static storage states no proven brand,
// because code can build a local object of it.  So no door gives a Ref of it.
struct StatesStatic;
struct[[= family_base{}]] BaseOfStatic {
    BaseOfStatic(BaseOfStatic const&) = delete("no copy");
    ShapeKind kind{};
    using class_family = ClassFamily<&BaseOfStatic::kind, ShapeKind::leaf, family_member<ShapeKind::sum, StatesStatic>>;
};
struct StatesStatic : BaseOfStatic {
    using brand_type = StaticStorageBrand;
};
static_assert(StatesClassFamily<BaseOfStatic> && !FamilyMemberOf<StatesStatic, BaseOfStatic>);
static_assert(!opens_try<StatesStatic, BaseOfStatic const&> && !opens_expect<StatesStatic, BaseOfStatic const&>);

// Statements that do not hold.  Each one refuses each door.
struct OtherBase;
struct OtherMember;
// A statement that names the tag member of a different class.
struct[[= family_base{}]] ForeignStatement {
    using brand_type = Family;
    ForeignStatement(ForeignStatement const&) = delete("no copy");
    ShapeKind kind{};
    using class_family = ClassFamily<&Shape::kind, ShapeKind::leaf, family_member<ShapeKind::sum, Sum>>;
};
// A statement with no mark.
struct NoMark {
    NoMark(NoMark const&) = delete("no copy");
    ShapeKind kind{};
    using class_family = ClassFamily<&NoMark::kind, ShapeKind::leaf, family_member<ShapeKind::sum, OtherMember>>;
};
// A tag member that is no enumeration.
struct[[= family_base{}]] IntegerTag {
    IntegerTag(IntegerTag const&) = delete("no copy");
    int kind = 0;
    using class_family = ClassFamily<&IntegerTag::kind, 0, family_member<1, OtherMember>>;
};
// Two equal tags.
struct[[= family_base{}]] RepeatedTag {
    RepeatedTag(RepeatedTag const&) = delete("no copy");
    ShapeKind kind{};
    using class_family = ClassFamily<&RepeatedTag::kind, ShapeKind::leaf, family_member<ShapeKind::leaf, OtherMember>>;
};
// A row of the base itself.
struct[[= family_base{}]] RowOfBase {
    RowOfBase(RowOfBase const&) = delete("no copy");
    ShapeKind kind{};
    using class_family = ClassFamily<&RowOfBase::kind, ShapeKind::leaf, family_member<ShapeKind::sum, RowOfBase>>;
};
// Two rows of one class.
struct[[= family_base{}]] RepeatedRow {
    RepeatedRow(RepeatedRow const&) = delete("no copy");
    ShapeKind kind{};
    using class_family = ClassFamily<&RepeatedRow::kind, ShapeKind::leaf, family_member<ShapeKind::sum, OtherMember>,
                                     family_member<ShapeKind::product, OtherMember>>;
};
// A base that copies: a copy of a member object into a base object would
// copy a tag of a class that the copy is not.
struct[[= family_base{}]] Copyable {
    ShapeKind kind{};
    using class_family = ClassFamily<&Copyable::kind, ShapeKind::leaf, family_member<ShapeKind::sum, OtherMember>>;
};
static_assert(!StatesClassFamily<ForeignStatement> && !StatesClassFamily<NoMark> && !StatesClassFamily<IntegerTag>);
static_assert(!StatesClassFamily<RepeatedTag> && !StatesClassFamily<RowOfBase> && !StatesClassFamily<RepeatedRow>);
static_assert(!StatesClassFamily<Copyable>);

// The kept parts of the base end with each member class, with no fact, so a
// walk reads them in the place and with the const of the base.  The base is
// no plain class.  A member class does not list its siblings.
[[nodiscard]] consteval bool lists_member_class(std::meta::info root, std::meta::info member) {
    TypeParts const& parts = std::meta::extract<TypeParts const&>(kept_parts_of(root));
    PartRun const run = parts.run();
    for (std::size_t index = parts.member_start; index < parts.size; ++index) {
        if (run[index].type == member) return run[index].facts == 0 && run[index].kept == std::meta::info{};
    }
    return false;
}
static_assert(type_parts_v<Shape>.states_class_family && !type_parts_v<Shape>.is_plain);
static_assert(lists_member_class(^^Shape, ^^Sum) && lists_member_class(^^Shape, ^^Product));
static_assert(!lists_member_class(^^Shape, ^^Stray) && !lists_member_class(^^Sum, ^^Product));
static_assert(!type_parts_v<Sum>.states_class_family);

// The base answers for each member class (rule 9 of foundation/Transfer.h).  Its own parts
// are const, so they pass each question.  One member class holds a mutable int, which two
// threads cannot write.  The other one holds only const parts, and it keeps its own
// answer, because its base subobject is no object of the first one.
struct Counting;
struct Constant;
struct[[= family_base{}]] Answering {
    ShapeKind const kind{};
    using class_family = ClassFamily<&Answering::kind, ShapeKind::leaf, family_member<ShapeKind::sum, Counting>,
                                     family_member<ShapeKind::product, Constant>>;
};
struct Counting : Answering {
    mutable int reads = 0;
};
struct Constant : Answering {
    int const number = 1;
};
static_assert(!::foundation::transfer::Shareable<Counting> && !::foundation::transfer::Synchronized<Counting>);
static_assert(!::foundation::transfer::Shareable<Answering> && !::foundation::transfer::Synchronized<Answering>);
static_assert(::foundation::transfer::Shareable<Constant> && ::foundation::transfer::Synchronized<Constant>);

// The same for a class on which a thread can wait: the walk finds the cell of a member
// class behind the base, and none behind the other member class.
struct Signalling;
struct Silent;
struct[[= family_base{}]] Waiting {
    ShapeKind const kind{};
    using class_family = ClassFamily<&Waiting::kind, ShapeKind::leaf, family_member<ShapeKind::sum, Signalling>,
                                     family_member<ShapeKind::product, Silent>>;
};
struct Signalling : Waiting {
    mutable Atomic<int> started{0};
};
struct Silent : Waiting {
    int const number = 1;
};
[[nodiscard]] consteval bool reaches_a_cell(std::meta::info type) {
    namespace transfer = ::foundation::transfer;
    return transfer::first_shared_cell(type, transfer::NondetTag::Absent) != std::meta::info{};
}
static_assert(reaches_a_cell(^^Waiting const&) && reaches_a_cell(^^Signalling const&));
static_assert(!reaches_a_cell(^^Silent const&) && !reaches_a_cell(^^Answering const&));

// A class that derives from a base with no statement: the walks read the base
// alone, so no gate sees the needle behind a reference of the base.
struct UnstatedBase {
    int word = 0;
};
struct UnstatedMember : UnstatedBase {
    Needle needle{};
};

// A gate reads a reference of the base as a reach of each member class: a
// place of the needle that only Sum holds is a writer behind a reference of a
// Shape.  A reference of a const Shape reaches the needle as const.
struct RefersShape {
    Shape& shape;
};
struct RefersConstShape {
    Shape const& shape;
};
struct RefersUnstatedBase {
    UnstatedBase& base;
};
static_assert(!ReachesNoWriterOf<RefersShape, Needle>);
static_assert(ReachesNoWriterOf<RefersConstShape, Needle>);
static_assert(ReachesNoWriterOf<RefersUnstatedBase, Needle>);

}  // namespace detail::class_family_checks

}  // namespace foundation::core
