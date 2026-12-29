// The compile-time checks of foundation/core/TypeWalk.h.

#include <foundation/core/TypeWalk.h>

#include <foundation/Brand.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/ArenaFrame.h>
#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DataAddress.h>
#include <foundation/core/Frame.h>
#include <foundation/core/HandoffSlot.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Link.h>
#include <foundation/core/List.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>
#include <utility>

namespace foundation::core {

namespace detail::type_walk_checks {

using ::foundation::alloc::EpochOf;

struct Needle {
    int value = 0;
};
struct Other {
    int value = 0;
};
struct CheckBrand final {};

// A class with parts of the given types.  A member of the type int is a leaf,
// which no walk reads.  A part can be a reference, which has no first value, so
// the constructor is there only for parts that have one.
template <class First, class Second = int, class Third = int>
struct Holds {
    constexpr Holds() noexcept
        requires(std::is_default_constructible_v<First> && std::is_default_constructible_v<Second>
                 && std::is_default_constructible_v<Third>)
        : first{}, second{}, third{} {}
    First first;
    Second second;
    Third third;
};

// A predicate with one parameter and one region: the walk reaches the needle
// by value, through a reference, a pointer or an array.  The form of a gate
// that asks for a target class.
struct ReachesNeedle {
    std::meta::info needle{};

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        std::meta::info const type = node.type;
        if (type == needle) return true;
        if (std::meta::is_pointer_type(type)) {
            walk.push_reached(std::meta::remove_pointer(type), node.region);
            return false;
        }
        if (std::meta::is_array_type(type)) {
            walk.push_reached(std::meta::remove_all_extents(type), node.region);
            return false;
        }
        HeldRun const parts = walk.held_parts(node);
        for (std::size_t index = 0; index < parts.size(); ++index) {
            TypePart const part = parts[index];
            if (part.has(PartFact::was_reference)) {
                walk.push_reached(part.type, node.region);
            } else {
                walk.push_held(part, node.region);
            }
        }
        return false;
    }
};

template <class Root>
[[nodiscard]] consteval bool reaches_needle() {
    return run_walk_(ReachesNeedle{^^Needle}, ^^Root, WalkRegion::first);
}

struct HoldsNeedle {
    int first = 0;
    Needle needle{};
};
struct DerivesNeedle : HoldsNeedle {};
// A class that reaches itself ends the walk with the visited pairs.
struct Ring : Holds<Ring*, Ring&, Other> {};
struct RingWithNeedle : Holds<RingWithNeedle*, Needle*> {};
static_assert(reaches_needle<Needle>() && reaches_needle<Needle const&>() && reaches_needle<Needle*>());
static_assert(reaches_needle<HoldsNeedle>() && reaches_needle<DerivesNeedle>() && reaches_needle<Holds<Needle&>>());
static_assert(reaches_needle<Holds<DerivesNeedle const*>>() && reaches_needle<Holds<Holds<Needle*>[3]>>());
static_assert(reaches_needle<Needle[2][3]>() && reaches_needle<RingWithNeedle>() && reaches_needle<RingWithNeedle*>());
static_assert(!reaches_needle<int>() && !reaches_needle<Other>() && !reaches_needle<Ring>());
static_assert(!reaches_needle<Holds<Other, Other*, Other&>>() && !reaches_needle<Holds<int*, long[4]>>());
static_assert(!reaches_needle<void (*)(Needle)>() && !reaches_needle<int Needle::*>(),
              "this predicate lists no part of a function type and of a pointer to member");

// held_parts gives the members that the kept parts hide: a borrow that is a
// specialization shows its arguments alone in its kept parts.
template <class Held>
class[[= ::foundation::transfer::refers{}]] CheckBorrow {
public:
    Held held_{};
};
static_assert(type_parts_v<CheckBorrow<Needle*>>.hides_members
              && type_parts_v<CheckBorrow<Needle*>>.member_start == type_parts_v<CheckBorrow<Needle*>>.size);
static_assert(reaches_needle<CheckBorrow<Needle*>>() && !reaches_needle<CheckBorrow<Other*>>());
static_assert(reaches_needle<Ref<Needle, CheckBrand>>() && reaches_needle<View<Needle>>());
static_assert(!reaches_needle<View<Other>>() && !reaches_needle<Ref<Other, CheckBrand>>());

// A closure gives its captures: a capture by copy is a part by value, and a
// capture by reference is a part by reference.
[[nodiscard]] consteval bool closures_give_their_captures() {
    Needle needle{};
    Other other{};
    HoldsNeedle holder{};
    int count = 0;
    auto by_reference = [&needle]() noexcept { return needle.value; };
    auto by_copy = [holder]() noexcept { return holder.first; };
    auto of_other = [&other, count]() noexcept { return other.value + count; };
    auto of_nothing = []() noexcept {};
    return reaches_needle<decltype(by_reference)>() && reaches_needle<decltype(by_copy)>()
        && !reaches_needle<decltype(of_other)>() && !reaches_needle<decltype(of_nothing)>();
}
static_assert(closures_give_their_captures());

// A predicate with two regions and a given type: the walk reaches the given
// class in a place that is not const.  C++ const is shallow, so the target of a
// pointer and of a reference keeps its own const, and a mutable member is
// writable.  The form of a gate that asks for a writer of an owner.
struct WritesGiven {
    static constexpr WalkRegion writable = WalkRegion::first;
    static constexpr WalkRegion read_only = WalkRegion::second;

    std::meta::info given{};

    [[nodiscard]] static consteval WalkRegion region_of_const_(bool is_const) {
        return is_const ? read_only : writable;
    }

    // A plain class holds no pointer and no reference, so a const object of it
    // reaches no writable place.
    [[nodiscard]] consteval bool is_free(WalkNode const& node) const {
        return node.region == read_only && is_class_or_union_(node.type) && node.may_read && is_plain_class_(node.type);
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        std::meta::info const type = node.type;
        if (type == given && node.region == writable) return true;
        if (std::meta::is_pointer_type(type)) {
            std::meta::info const pointee = std::meta::remove_pointer(type);
            if (!std::meta::is_function_type(pointee)) {
                walk.push_reached(pointee, region_of_const_(std::meta::is_const_type(pointee)));
            }
            return false;
        }
        if (std::meta::is_array_type(type)) {
            walk.push_reached(std::meta::remove_all_extents(type), node.region);
            return false;
        }
        HeldRun const parts = walk.held_parts(node);
        for (std::size_t index = 0; index < parts.size(); ++index) {
            TypePart const part = parts[index];
            if (part.has(PartFact::was_reference)) {
                walk.push_reached(part.type, region_of_const_(part.has(PartFact::was_const)));
            } else if (part.has(PartFact::is_mutable)) {
                walk.push_held(part, writable);
            } else {
                walk.push_held(part, part.has(PartFact::was_const) ? read_only : node.region);
            }
        }
        return false;
    }
};

struct MutableNeedle {
    mutable Needle needle{};
};
struct ConstNeedle {
    Needle const needle{};
};
template <class Root>
inline constexpr bool writes_in_writable = kept_walk_v<WritesGiven, WritesGiven::writable, Root, Needle>;
template <class Root>
inline constexpr bool writes_in_read_only = kept_walk_v<WritesGiven, WritesGiven::read_only, Root, Needle>;
static_assert(writes_in_writable<Needle> && writes_in_writable<HoldsNeedle> && writes_in_writable<Holds<Needle*>>);
static_assert(!writes_in_writable<ConstNeedle> && !writes_in_writable<Holds<Needle const*>>);
static_assert(!writes_in_writable<Other> && !writes_in_writable<Holds<Needle const&>>);
static_assert(!writes_in_read_only<Needle> && !writes_in_read_only<HoldsNeedle> && !writes_in_read_only<ConstNeedle>);
static_assert(writes_in_read_only<Holds<Needle*>> && writes_in_read_only<MutableNeedle>,
              "a const object still reaches the target of its pointer and its mutable member as writable");
static_assert(writes_in_read_only<Holds<Needle*> const*> && !writes_in_read_only<Holds<Needle const*> const*>);

// The answer of a root from the kept answers, with the two forms of the tests,
// against one walk with no kept answer.
template <class Root>
[[nodiscard]] consteval bool is_clear_by_name() {
    return is_clear_named_root_<WritesGiven, Needle>(^^Root, WritesGiven::writable);
}
template <class Root>
[[nodiscard]] consteval bool is_clear_by_reflection() {
    KeptTests tests = KeptTests::made_for<WritesGiven>(^^Needle);
    return is_clear_root_(WritesGiven{^^Needle}, ^^Root, WritesGiven::writable, tests);
}
template <class Root>
[[nodiscard]] consteval bool is_clear_in_one_walk() {
    return !run_walk_(WritesGiven{^^Needle}, ^^Root, WritesGiven::writable);
}
template <class Root>
[[nodiscard]] consteval bool is_found_in_each_form() {
    return !is_clear_by_name<Root>() && !is_clear_by_reflection<Root>() && !is_clear_in_one_walk<Root>();
}
template <class Root>
[[nodiscard]] consteval bool is_clear_in_each_form() {
    return is_clear_by_name<Root>() && is_clear_by_reflection<Root>() && is_clear_in_one_walk<Root>();
}
static_assert(is_found_in_each_form<HoldsNeedle>() && is_found_in_each_form<Needle*>());
static_assert(is_found_in_each_form<RingWithNeedle>() && is_found_in_each_form<Holds<Holds<Needle*>[3]>>());
static_assert(is_clear_in_each_form<int>() && is_clear_in_each_form<Holds<Needle const*>>());
static_assert(is_clear_in_each_form<Ring>() && is_clear_in_each_form<ConstNeedle>());
// The answer of a closure is the union of the answers of its captures: a
// capture by reference is writable unless it is const.
[[nodiscard]] consteval bool closures_join_their_captures() {
    Needle needle{};
    Needle const fixed{};
    Other other{};
    HoldsNeedle holder{};
    Holds<Needle*> const pointer{};
    Holds<Needle const*> reader{};
    int count = 0;
    auto by_reference = [&needle]() noexcept { return needle.value; };
    auto by_copy = [holder]() noexcept { return holder.first; };
    auto through_pointer = [&pointer]() noexcept { return pointer.second; };
    auto by_const_reference = [&fixed, &reader]() noexcept { return fixed.value + reader.second; };
    auto of_other = [&other, count]() noexcept { return other.value + count; };
    auto of_nothing = []() noexcept {};
    return is_found_in_each_form<decltype(by_reference)>() && is_found_in_each_form<decltype(by_copy)>()
        && is_found_in_each_form<decltype(through_pointer)>() && is_clear_in_each_form<decltype(by_const_reference)>()
        && is_clear_in_each_form<decltype(of_other)>() && is_clear_in_each_form<decltype(of_nothing)>();
}
static_assert(closures_join_their_captures());

// A predicate that keeps a list in place of a bool: the classes that the root
// points at.  The form of a gate whose parameter is new at each call: it keeps
// the list with no parameter, and judges the parameter from the list.
struct PointeeList {
    std::meta::info first{};
    std::meta::info second{};
    std::size_t size = 0;

    [[nodiscard]] consteval bool is_clear() const { return size == 0; }
    [[nodiscard]] consteval bool holds(std::meta::info type) const {
        return (size > 0 && first == type) || (size > 1 && second == type);
    }
};
struct ListsPointees {
    PointeeList listed{};

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) {
        std::meta::info const type = node.type;
        if (std::meta::is_pointer_type(type)) {
            std::meta::info const pointee = ::foundation::reflect::bare_type(std::meta::remove_pointer(type));
            if (!is_class_or_union_(pointee) || listed.holds(pointee)) return false;
            if (listed.size == 0) listed.first = pointee;
            if (listed.size == 1) listed.second = pointee;
            ++listed.size;
            return false;
        }
        HeldRun const parts = walk.held_parts(node);
        for (std::size_t index = 0; index < parts.size(); ++index) {
            TypePart const part = parts[index];
            if (!part.has(PartFact::was_reference)) walk.push_held(part, node.region);
        }
        return false;
    }

    [[nodiscard]] consteval PointeeList result(bool /*is_found*/) const { return listed; }
};
using TwoPointers = Holds<Holds<Needle*>, Other*, Needle*>;
template <class Root>
inline constexpr PointeeList const& pointees = kept_walk_v<ListsPointees, WalkRegion::first, Root>;
static_assert(pointees<TwoPointers>.size == 2 && pointees<TwoPointers>.holds(^^Needle)
              && pointees<TwoPointers>.holds(^^Other) && !pointees<TwoPointers>.holds(^^Ring));
static_assert(pointees<HoldsNeedle>.is_clear() && pointees<int>.is_clear());
template <class Root>
[[nodiscard]] consteval bool points_at_nothing() {
    KeptTests tests = KeptTests::named<ListsPointees>();
    return is_clear_root_(ListsPointees{}, ^^Root, WalkRegion::first, tests);
}
static_assert(points_at_nothing<HoldsNeedle>() && !points_at_nothing<TwoPointers>());
static_assert(!points_at_nothing<Holds<Needle const*>>());

// The predicate NamesBrand only names types: the brand at a depth of the
// template arguments.  push_named asks nothing of a type, so a tag that the
// unit only declares is a node like each other.  The verdict is the verdict of
// names_brand of foundation/core/Choice.h.
template <class... Args>
struct NamesArguments;
struct DeclaredTag;
template <class Type>
[[nodiscard]] consteval bool names_brand_as_main(bool is_named) {
    return run_walk_(NamesBrand{^^CheckBrand}, ^^Type, WalkRegion::first) == is_named
        && names_brand(^^Type, ^^CheckBrand) == is_named;
}
static_assert(names_brand_as_main<CheckBrand>(true) && names_brand_as_main<Ref<Needle, CheckBrand>>(true));
static_assert(names_brand_as_main<NamesArguments<int, NamesArguments<DeclaredTag, CheckBrand>>>(true));
static_assert(names_brand_as_main<NamesArguments<DeclaredTag, Other>>(false) && names_brand_as_main<int>(false));
static_assert(names_brand_as_main<View<Needle>>(false));

// The predicate ReachesWriter with a holder: a place that is not const and
// whose type is Needle is a hit.  HoldsNoWriterOf starts at the root as a
// place that is not const.
template <class Root>
inline constexpr bool reaches_writer = !HoldsNoWriterOf<Root, Needle>;
static_assert(reaches_writer<Needle> && reaches_writer<HoldsNeedle> && reaches_writer<DerivesNeedle>);
static_assert(reaches_writer<Holds<Needle*>> && reaches_writer<Holds<Needle&>> && reaches_writer<Holds<Needle[2]>>);
static_assert(!reaches_writer<Other> && !reaches_writer<int> && !reaches_writer<Ring>);
static_assert(!reaches_writer<Holds<Needle const*>> && !reaches_writer<Holds<Needle const&>>);
// C++ const is shallow.  A const member is no writer, also in a place that is
// not const.  A const place makes const only what it holds by value, and not a
// mutable member, and not the target of a pointer or of a reference.
static_assert(!reaches_writer<ConstNeedle> && !reaches_writer<Holds<ConstNeedle&>>);
static_assert(!reaches_writer<Holds<HoldsNeedle const&>> && reaches_writer<Holds<MutableNeedle const&>>);
static_assert(reaches_writer<Holds<Holds<Needle*> const&>> && reaches_writer<Holds<Holds<Needle&> const*>>);
static_assert(!reaches_writer<Holds<Holds<Needle const*> const*>> && reaches_writer<Holds<HoldsNeedle**>>);
// A borrow and an owner give their members, so the target of their pointer
// keeps its own const, also behind a const reference.
static_assert(reaches_writer<View<Needle>> && !reaches_writer<View<Needle const>>);
static_assert(reaches_writer<Holds<Ref<Needle, CheckBrand> const&>> && !reaches_writer<Ref<Needle const, CheckBrand>>);
static_assert(reaches_writer<Holds<Box<Needle> const&>> && reaches_writer<Holds<View<HoldsNeedle> const&>>);
// A function type gives its result and each parameter, and a pointer to member
// its class and its member type, each with its own const.
static_assert(reaches_writer<Holds<void (*)(Needle&)>> && !reaches_writer<Holds<void (*)(Needle const&)>>);
static_assert(reaches_writer<Holds<Needle (*)()>> && reaches_writer<Holds<Needle Other::*>>);
static_assert(!reaches_writer<Holds<int Other::*>> && !reaches_writer<Holds<void (*)(Other&)>>);
// An array that a class holds by value gives its element.  An array of a class
// behind a reference or a pointer is a hit with no read of its element.
static_assert(reaches_writer<Holds<Holds<Needle*>[2]>> && !reaches_writer<Holds<Other[2]>>);
static_assert(reaches_writer<Holds<Other (&)[2]>> && reaches_writer<Holds<Other (*)[2]>>);
static_assert(!reaches_writer<Holds<int (&)[2]>> && !reaches_writer<Holds<int (*)[2]>>);
// A class gives its template arguments only when it states that it holds their
// values.  An argument that it holds is const when its place is const, and an
// argument that is a reference keeps its own const.
template <class Value>
struct[[= ::foundation::transfer::payload_cell{}]] CheckCell {
    long raw = 0;
};
template <class Value>
struct Phantom {
    long raw = 0;
};
static_assert(reaches_writer<CheckCell<Needle>> && !reaches_writer<Phantom<Needle>>);
static_assert(!reaches_writer<Holds<CheckCell<Needle> const&>> && reaches_writer<Holds<CheckCell<Needle&> const&>>);
static_assert(reaches_writer<Holds<CheckCell<Needle*> const&>> && !reaches_writer<Holds<Phantom<Needle&>&>>);
// A closure gives its captures: the answer is the union of their kept answers.
[[nodiscard]] consteval bool closures_reach_writers() {
    Needle needle{};
    Needle const fixed{};
    MutableNeedle const holder{};
    Other other{};
    auto by_reference = [&needle]() noexcept { return needle.value; };
    auto by_copy = [needle]() noexcept { return needle.value; };
    auto by_const_reference = [&fixed, &other]() noexcept { return fixed.value + other.value; };
    auto through_mutable = [&holder]() noexcept { return holder.needle.value; };
    auto of_nothing = []() noexcept {};
    return reaches_writer<decltype(by_reference)> && reaches_writer<decltype(by_copy)>
        && !reaches_writer<decltype(by_const_reference)> && reaches_writer<decltype(through_mutable)>
        && !reaches_writer<decltype(of_nothing)>;
}
static_assert(closures_reach_writers());

// A class with no part: each member and each type argument of it is of a leaf
// type.  The walk does not open it.  A borrow hides its members, so it is no
// such class, and a class whose type argument is a class has a part.
template <class Class>
inline constexpr bool has_no_part = std::meta::is_convertible_type(^^Class*, ^^NoPartTest);
static_assert(has_no_part<Needle> && has_no_part<Other> && has_no_part<Holds<int>> && has_no_part<Phantom<int>>);
static_assert(!has_no_part<HoldsNeedle> && !has_no_part<Holds<Needle*>> && !has_no_part<Holds<int&>>);
static_assert(!has_no_part<View<int>> && !has_no_part<Phantom<Needle>> && !has_no_part<Ref<int, CheckBrand>>);
// The kept answer of a class with no part is clear with no walk, unless its own
// place can be a hit: a writable place of the holder, and each writable place of
// a walk that looks for a brand.
template <class Root>
[[nodiscard]] consteval bool is_free_in(WalkRegion region, std::meta::info brand) {
    return ReachesWriter{^^Needle, brand}.is_free(reached_node_(^^Root, region));
}
static_assert(is_free_in<Other>(ReachesWriter::writable, std::meta::info{})
              && is_free_in<Other>(ReachesWriter::owned, std::meta::info{})
              && is_free_in<Needle>(ReachesWriter::read_only, std::meta::info{})
              && is_free_in<Needle>(ReachesWriter::owned, std::meta::info{}));
static_assert(!is_free_in<Needle>(ReachesWriter::writable, std::meta::info{})
              && !is_free_in<Other>(ReachesWriter::writable, ^^CheckBrand)
              && !is_free_in<HoldsNeedle>(ReachesWriter::read_only, std::meta::info{})
              && !is_free_in<View<int>>(ReachesWriter::owned, std::meta::info{}));
static_assert(is_free_in<Other>(ReachesWriter::read_only, ^^CheckBrand));

// ReachesNoWriterOf starts in the region owned: the bytes of the root itself
// are no hit.  Only a place that the root reaches through a pointer, a
// reference or a borrow is one.
template <class Root>
inline constexpr bool reaches_outside_writer = !ReachesNoWriterOf<Root, Needle>;
static_assert(!reaches_outside_writer<Needle> && !reaches_outside_writer<HoldsNeedle>);
static_assert(!reaches_outside_writer<MutableNeedle> && !reaches_outside_writer<Holds<Needle[2]>>);
static_assert(reaches_outside_writer<Holds<Needle&>> && reaches_outside_writer<Holds<Needle*>>);
static_assert(reaches_outside_writer<Holds<Holds<Needle&>>> && reaches_outside_writer<Holds<HoldsNeedle* [2]>>);
static_assert(reaches_outside_writer<View<Needle>> && !reaches_outside_writer<Holds<Needle const&>>);
static_assert(!reaches_outside_writer<Holds<ConstNeedle&>> && reaches_outside_writer<Holds<MutableNeedle const&>>);

// The predicate ReachesWriter with a brand: a place that is not const and
// whose type names the brand in its template arguments, or states it as its
// member brand_type, is a hit.  A place of the brand type itself is no hit.
struct Carrier {
    using brand_type = CheckBrand;
    int value = 0;
};
struct SecondBrand final {};
// Each holder is no specialization, so its own type names no brand.
struct ReachesBrandedRef {
    Ref<Needle, CheckBrand>& at;
};
struct HoldsBrandedRef {
    Ref<Needle, CheckBrand> at;
};
struct ReachesBrand {
    CheckBrand& at;
};
struct ReadsCarrier {
    Carrier const& at;
};
struct ReadsBrandedRef {
    Ref<Needle, CheckBrand> const& at;
};
struct ReadsRefOfCarrier {
    Ref<Carrier, SecondBrand> const& at;
};
struct ReachesPhantom {
    Phantom<CheckBrand>& at;
};
template <class Root>
inline constexpr bool reaches_carrier = !HoldsNoWriterOf<Root, void, CheckBrand>;
static_assert(reaches_carrier<Ref<Needle, CheckBrand>> && reaches_carrier<ReachesBrandedRef>);
static_assert(reaches_carrier<HoldsBrandedRef> && reaches_carrier<Carrier> && reaches_carrier<Holds<Carrier*>>);
static_assert(reaches_carrier<Holds<Holds<Carrier>&>> && reaches_carrier<ReachesPhantom>);
// A specialization that names the brand at a depth is a hit as a root too.
static_assert(reaches_carrier<Holds<CheckBrand&>> && reaches_carrier<Holds<Ref<Needle, CheckBrand> const&>>);
static_assert(!reaches_carrier<CheckBrand> && !reaches_carrier<ReachesBrand> && !reaches_carrier<ReadsCarrier>);
// A const reference to a Ref of the brand is no writer of the Ref, and it
// still reaches the target of the Ref as a writer.
static_assert(!reaches_carrier<ReadsBrandedRef> && reaches_carrier<ReadsRefOfCarrier>);
static_assert(!reaches_carrier<Ref<Needle, SecondBrand>> && !reaches_carrier<HoldsNeedle>);
// A carrier has no part, and a writable carrier is a hit, so it is free only in
// a const place.
static_assert(has_no_part<Carrier> && !is_free_in<Carrier>(ReachesWriter::writable, ^^CheckBrand)
              && is_free_in<Carrier>(ReachesWriter::read_only, ^^CheckBrand));
// The region named gives the answer of names_brand of foundation/core/Choice.h
// for each type: the type is the brand, or a specialization that names it at a
// depth of its type arguments.  A pointer and an array name nothing.
template <class Type>
[[nodiscard]] consteval bool names_in_region_as_main(bool is_named) {
    return run_walk_(ReachesWriter{std::meta::info{}, ^^CheckBrand}, ^^Type, ReachesWriter::named) == is_named
        && names_brand(^^Type, ^^CheckBrand) == is_named;
}
static_assert(names_in_region_as_main<CheckBrand>(true) && names_in_region_as_main<Ref<Needle, CheckBrand>>(true));
static_assert(names_in_region_as_main<NamesArguments<int, NamesArguments<DeclaredTag, CheckBrand>>>(true));
static_assert(names_in_region_as_main<NamesArguments<CheckBrand const&, int>>(true));
static_assert(names_in_region_as_main<NamesArguments<DeclaredTag, Other>>(false)
              && names_in_region_as_main<int>(false));
static_assert(names_in_region_as_main<View<Needle>>(false) && names_in_region_as_main<Holds<CheckBrand>>(true));
static_assert(names_in_region_as_main<CheckBrand*>(false) && names_in_region_as_main<Holds<CheckBrand*>>(false));
static_assert(names_in_region_as_main<CheckBrand[2]>(false) && names_in_region_as_main<Phantom<Holds<Other>>>(false));

// ReachesNoWriterOf with an array type as its holder, which is the gate of a
// body of build_fixed_array of foundation/core/Array.h.  The walk of the
// arguments of build_at of that header has its rows in the check file of
// Array.h.
using Ints = FixedArray<int, 4>;
struct Named {
    int first = 0;
    Ints array{};
};
struct ConstNamed {
    int first = 0;
    Ints const array{};
};
struct MutableNamed {
    int first = 0;
    mutable Ints array{};
};
struct Nested {
    int first = 0;
    Option<Ints> part{};
};
struct OtherArray {
    FixedArray<int, 5> five{};
};
template <class Part>
struct BodyWith {
    Part part{};
    void operator()(auto) const noexcept {}
};
template <class Part>
struct BodyInBody {
    BodyWith<Part> inner;
    void operator()(auto) const noexcept {}
};
// True when the body reaches a writer of Ints.  The walk for each array type
// that the door builds must refuse such a body too (ReachesNoWriterOfEach with
// BuiltArrayTest of foundation/core/Array.h).  A body that it admits reads
// here as no writer, so the row of that body fails.
template <class Body>
[[nodiscard]] consteval bool body_writes() {
    return !ReachesNoWriterOf<Body, Ints> && !ReachesNoWriterOfEach<Body, BuiltArrayTest>;
}
template <class Part>
inline constexpr bool writes = body_writes<BodyWith<Part>>();
// The walk for each array type alone.  It refuses a body that reaches a writer
// of an array of a different type, which the walk for Ints admits.
template <class Part>
inline constexpr bool writes_one_built = !ReachesNoWriterOfEach<BodyWith<Part>, BuiltArrayTest>;
static_assert(writes_one_built<OtherArray&> && !writes<OtherArray&> && writes_one_built<FixedArray<long, 2>*>);
static_assert(writes_one_built<Ints&> && writes_one_built<Named*> && writes_one_built<View<Ints>>);
static_assert(!writes_one_built<Ints const&> && !writes_one_built<Ints> && !writes_one_built<OtherArray>);
static_assert(!writes_one_built<int&> && !writes_one_built<View<int>> && !writes_one_built<Other&>);

static_assert(writes<Ints&> && writes<Ints*> && writes<Named&> && writes<Named*> && writes<Nested&>);
static_assert(writes<View<Ints>> && writes<Ref<Ints, CheckBrand>> && writes<View<Named>>);
static_assert(writes<Ref<Named, CheckBrand>> && body_writes<BodyInBody<Nested&>>());
static_assert(!writes<Ints const&> && !writes<Ints const*> && !writes<Ints> && !writes<Named const&>);
static_assert(!writes<View<Ints const>> && !writes<Ref<Ints const, CheckBrand>> && !writes<View<Named const>>);
static_assert(!writes<OtherArray&> && !writes<int&> && !writes<View<int>> && !writes<int>);
// A value of the array type in the bytes of the body is a copy, at each depth.
static_assert(!writes<Named> && !writes<Holds<Named>> && !writes<Nested> && !writes<Holds<Ints[2]>>);
// A part of the body at each depth by value.
static_assert(writes<Holds<Named&>> && writes<Holds<Holds<Named&>>> && writes<Holds<Named*>>);
// A holder by value in the target, at each depth, and in an array by value.
static_assert(writes<Holds<Named>&> && writes<Holds<Holds<Named>>*> && writes<Holds<Named[2]>&>);
// The other borrow classes and the owners of the base, by their members.
static_assert(writes<Link<Ints, CheckBrand>> && writes<ViewMut<Ints, CheckBrand>> && writes<RefMut<Ints, CheckBrand>>);
static_assert(writes<Box<Ints>> && writes<Box<Ints>&> && writes<FixedList<Ints, 8>&>);
static_assert(writes<Option<Ref<Ints, CheckBrand>>> && writes<Option<Ints>&>);
// The const rule.  A const member is no writer, so a holder with a const array
// member passes behind a reference that is not const.  A mutable member is a
// writer behind a const reference too.
static_assert(!writes<ConstNamed&> && !writes<Holds<ConstNamed>*> && writes<MutableNamed const&>);
static_assert(!writes<Holds<Named> const&> && writes<Holds<Named*> const&> && writes<Holds<MutableNamed> const*>);
// A View or a Ref of a specialization that holds the array, an array of
// pointers in the body, and a holder behind two steps.
static_assert(writes<View<Holds<Ints>>> && writes<Ref<Holds<Named>, CheckBrand>>);
static_assert(writes<View<FixedArray<Ints, 2>>> && writes<Holds<Named* [2]>>);
static_assert(writes<Holds<Ref<Named, CheckBrand>[2]>> && !writes<Holds<Ref<Named const, CheckBrand>[2]>>);
static_assert(writes<Holds<Named*>&> && writes<Named**> && writes<Holds<Box<Named>> const&>);
// An array of a class behind a reference or a pointer is a hit with no read of
// its element, also when the element holds no array.  A function type and a
// pointer to member are hits by the types that they name.
static_assert(writes<Named (&)[2]> && writes<Named (*)[2]> && writes<Ints (&)[2]> && writes<Other (&)[2]>);
static_assert(!writes<int (&)[2]> && writes<void (*)(Ints&)> && !writes<void (*)(Ints const&)>);
static_assert(writes<Ints Other::*> && !writes<int Other::*>);
// A closure is a body as a class is.
[[nodiscard]] consteval bool closure_bodies_write() {
    Ints built{};
    Named named{};
    Holds<Named> holder{};
    int count = 0;
    auto names_array = [&built](auto) noexcept { return built.size(); };
    auto names_holder = [&named, count](auto) noexcept { return named.first + count; };
    auto names_wrapped = [&holder](auto) noexcept { return holder.second; };
    auto reads_array = [&fixed = static_cast<Ints const&>(built), &count](auto) noexcept {
        return fixed.size() + static_cast<std::size_t>(count);
    };
    auto copies_array = [built, named](auto) noexcept { return built.size() + static_cast<std::size_t>(named.first); };
    auto names_nothing = [](auto) noexcept {};
    return body_writes<decltype(names_array)>() && body_writes<decltype(names_holder)>()
        && body_writes<decltype(names_wrapped)>() && !body_writes<decltype(reads_array)>()
        && !body_writes<decltype(copies_array)>() && !body_writes<decltype(names_nothing)>();
}
static_assert(closure_bodies_write());

// The brand walks of the frame doors: names_brand of foundation/core/Choice.h
// on the engine, and the one rule of a scope brand, is_scope_brand_ of
// foundation/core/TypeParts.h.  Each old loop and the rule stand here as an
// oracle, and each engine form and each function of a header gives the
// verdict of its oracle, for each type of a corpus and each brand of a list.
// The corpus holds the
// types of the check files of the frame doors, the sums, Branded and the
// arena frame, and the shapes that the old loops read in a different way than
// a plain walk: a reference, a const or a pointer in a type argument, a value
// argument, an incomplete class, a closure and an integer sequence.

// names_brand before it moved onto the engine.
[[nodiscard]] consteval bool old_names_brand(std::meta::info type, std::meta::info brand) {
    std::meta::info const bare = std::meta::dealias(std::meta::remove_cvref(type));
    if (bare == brand) return true;
    if (!std::meta::has_template_arguments(bare)) return false;
    std::size_t const count = template_argument_count(bare);
    for (std::size_t index = 0; index < count; ++index) {
        std::meta::info const argument = template_argument_at(bare, index);
        if (std::meta::is_type(argument) && old_names_brand(argument, brand)) return true;
    }
    return false;
}

// A member that is a call operator with the mark of a scope brand.
[[nodiscard]] consteval bool is_marked_call(std::meta::info member) {
    return std::meta::is_function(member) && std::meta::is_operator_function(member)
        && std::meta::operator_of(member) == std::meta::operators::op_parentheses
        && ::foundation::reflect::carries_annotation(member, ^^::foundation::brand::scope_brand);
}

// The one rule of a scope brand, as a plain recursion: a complete class with
// no name and no template arguments whose call operator holds the mark, or a
// complete specialization with a type argument that is a scope brand.  A
// named class and a specialization whose own call operator holds the mark are
// no scope brand.  A const or a volatile changes no answer.
[[nodiscard]] consteval bool scope_brand_by_rule(std::meta::info spelled) {
    std::meta::info const type = std::meta::remove_cv(spelled);
    if (!std::meta::is_class_type(type) || !std::meta::is_complete_type(type)) return false;
    if (!std::meta::has_template_arguments(type)) {
        return !std::meta::has_identifier(type)
            && ::foundation::reflect::find_member(type, std::meta::access_context::current(), is_marked_call)
                   != std::meta::info{};
    }
    std::size_t const count = template_argument_count(type);
    for (std::size_t index = 0; index < count; ++index) {
        std::meta::info const argument = template_argument_at(type, index);
        if (std::meta::is_type(argument) && scope_brand_by_rule(std::meta::dealias(argument))) return true;
    }
    return false;
}

// The engine form.
[[nodiscard]] consteval bool engine_names_brand(std::meta::info type, std::meta::info brand) {
    WalkNode const root{::foundation::reflect::bare_type(type), std::meta::info{}, WalkRegion::first, false};
    return run_walk_from_(NamesBrand{brand}, root);
}

// A list of types, read by its template arguments, and the answer of a
// compare with no disagreement.
template <class... Types>
struct BrandCorpus final {};
struct EachVerdictAgrees final {};

// The first type of the corpus on which the engine form or the function of a
// header disagrees with its oracle, or EachVerdictAgrees.  is_scope_brand_ of
// the type with its alias read is compared with the rule, and names_brand for
// each brand of the list.  Complexity: the corpus times the brands, times one
// walk.
[[nodiscard]] consteval std::meta::info first_disagreement(std::meta::info types, std::meta::info brands) {
    std::meta::info const listed = std::meta::dealias(types);
    std::meta::info const named = std::meta::dealias(brands);
    std::size_t const type_count = template_argument_count(listed);
    std::size_t const brand_count = template_argument_count(named);
    for (std::size_t index = 0; index < type_count; ++index) {
        std::meta::info const type = template_argument_at(listed, index);
        std::meta::info const unaliased = std::meta::dealias(type);
        if (is_scope_brand_(unaliased) != scope_brand_by_rule(unaliased)) return type;
        for (std::size_t place = 0; place < brand_count; ++place) {
            std::meta::info const brand = template_argument_at(named, place);
            bool const old_named = old_names_brand(type, brand);
            if (names_brand(type, brand) != old_named || engine_names_brand(type, brand) != old_named) return type;
        }
    }
    return ^^EachVerdictAgrees;
}

template <class Brand>
struct BrandProof final {};
template <class Inner, std::size_t Position>
struct WrapsBrand final {};
template <auto Value, class Type>
struct ValueAndType final {};
enum class CheckError : unsigned char {
    refused
};
// A named class and a specialization whose own call operator holds the mark
// of a scope brand.  Neither one is a scope brand.
struct NamedMarkedCall final {
    [[= ::foundation::brand::scope_brand{}]] void operator()() const noexcept {}
};
template <class Brand>
struct MarkedCall final {
    [[= ::foundation::brand::scope_brand{}]] void operator()() const noexcept {}
};
struct[[= ::foundation::brand::arena_member_brand{}]] MemberTag final {};
struct[[= ::foundation::brand::arena_family_brand{}]] FamilyTag final {};
using CheckRef = Ref<int, CheckBrand>;

// The shapes of the check files of Frame.h, Choice.h, OneOf.h, Branded.h,
// ArenaFrame.h and this header, with the base types that a frame result holds.
using FrameCorpus = BrandCorpus<
    int, int&, int const, void, CheckBrand, CheckBrand const&, CheckBrand*, CheckBrand[2], CheckBrand const,
    void(CheckBrand), CheckBrand Needle::*, SecondBrand, Needle, DeclaredTag, NamesArguments<int>, Record<int, bool>,
    Record<int, Option<BrandedIndex<CheckBrand>>>, Option<CheckRef>, Option<int>, CheckRef, RefMut<int, CheckBrand>,
    ViewMut<int, CheckBrand>, View<int>, View<CheckRef>, BrandProof<CheckBrand>, BrandProof<SecondBrand>,
    Holds<CheckBrand>, Holds<CheckBrand*>, Holds<CheckBrand const&, int>, Phantom<Holds<Needle>>,
    NamesArguments<DeclaredTag, Needle>, NamesArguments<int, NamesArguments<DeclaredTag, CheckBrand>>,
    NamesArguments<CheckBrand const&, int>, ValueAndType<4, CheckBrand>, ValueAndType<'a', Needle>,
    Result<CheckRef, CheckError>, Result<int, CheckError>, OneOf<int, CheckRef>, OneOf<int, Needle>, Box<Needle>,
    Box<BrandProof<CheckBrand>>, Ints, LoanKey<CheckBrand>, BrandedIndex<CheckBrand>, BrandedView<int, CheckBrand>,
    Link<int, CheckBrand>, ArenaRun<int, CheckBrand>, FrameLink<int, CheckBrand>, EpochOf<MemberTag>,
    Ref<int, EpochOf<MemberTag>>, MemberTag, FamilyTag, Unkeyed, ::foundation::brand::DefaultBrand,
    std::integer_sequence<int, 1, 2>, NamedMarkedCall, MarkedCall<int>, Holds<NamedMarkedCall>, Holds<MarkedCall<int>>,
    NamedMarkedCall const, WrapsBrand<CheckBrand, 0>, WrapsBrand<WrapsBrand<CheckBrand, 1>, 0>>;
using NamedBrands = BrandCorpus<CheckBrand, SecondBrand, Needle, MemberTag, EpochOf<MemberTag>>;
static_assert(first_disagreement(^^FrameCorpus, ^^NamedBrands) == ^^EachVerdictAgrees,
              std::meta::display_string_of(first_disagreement(^^FrameCorpus, ^^NamedBrands)));

// The old verdicts that the corpus shows, so a compare of two forms that both
// lost a verdict fails too.
static_assert(old_names_brand(^^BrandProof<CheckBrand>, ^^CheckBrand)
              && old_names_brand(^^CheckBrand const&, ^^CheckBrand));
static_assert(old_names_brand(^^NamesArguments<int, NamesArguments<DeclaredTag, CheckBrand>>, ^^CheckBrand));
static_assert(!old_names_brand(^^Holds<CheckBrand*>, ^^CheckBrand) && !old_names_brand(^^CheckBrand[2], ^^CheckBrand));
static_assert(!old_names_brand(^^ValueAndType<4, Needle>, ^^CheckBrand) && !old_names_brand(^^int, ^^CheckBrand));
// The decided answer of the one rule for a named class and a specialization
// whose own call operator holds the mark: no scope brand, also inside a
// specialization.
static_assert(!is_scope_brand_(^^NamedMarkedCall) && !is_scope_brand_(^^MarkedCall<int>));
static_assert(!is_scope_brand_(^^Holds<MarkedCall<int>>) && !is_scope_brand_(^^Holds<NamedMarkedCall>));
static_assert(!is_scope_brand_(^^NamedMarkedCall const) && !is_scope_brand_(^^Holds<NamedMarkedCall const>));
static_assert(!scope_brand_by_rule(^^MarkedCall<int>) && !scope_brand_by_rule(^^CheckBrand));
static_assert(!scope_brand_by_rule(^^NamesArguments<int>) && !scope_brand_by_rule(^^int&));

// The shapes of a scope brand and of a fresh brand: the closure type of each
// mint, a specialization that names one at a depth, and a type argument that
// is a reference, a pointer or a const of one.  The closures are local to the
// function, as a scope brand is local to its scope.  The result is the first
// type of a disagreement.
[[nodiscard]] consteval std::meta::info first_scope_disagreement() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    using Fresh = CRUCIBLE_FRESH_BRAND;
    auto generic = [](auto value) noexcept { return value; };
    using Generic = decltype(generic);
    using ScopeCorpus = BrandCorpus<Scope, Fresh, Generic, WrapsBrand<Scope, 0>, WrapsBrand<WrapsBrand<Scope, 1>, 0>,
                                    WrapsBrand<Scope const&, 0>, WrapsBrand<Scope*, 0>, WrapsBrand<Scope const, 0>,
                                    WrapsBrand<Fresh, 0>, Holds<Scope>, Holds<Scope&, int>, Ref<int, Scope>,
                                    ViewMut<int, Scope>, RefMut<Needle, Scope>, Option<Ref<int, Scope>>,
                                    BrandedIndex<Scope>, BrandedView<int, Scope>, Ref<int, Fresh>, LoanKey<Fresh>,
                                    BrandProof<Scope>, Record<int, BrandedIndex<Scope>>, Scope const, Scope&, Scope*>;
    return first_disagreement(^^ScopeCorpus, ^^BrandCorpus<Scope, Fresh, CheckBrand>);
}
static_assert(first_scope_disagreement() == ^^EachVerdictAgrees,
              std::meta::display_string_of(first_scope_disagreement()));

// The verdicts of the rule for the scope corpus.  The result is the number of
// the first verdict that does not hold, or zero.
[[nodiscard]] consteval int first_lost_scope_verdict() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    using Fresh = CRUCIBLE_FRESH_BRAND;
    auto generic = [](auto value) noexcept { return value; };
    if (!scope_brand_by_rule(std::meta::dealias(^^Scope))) return 1;
    if (!scope_brand_by_rule(^^WrapsBrand<WrapsBrand<Scope, 1>, 0>)) return 2;
    if (scope_brand_by_rule(std::meta::dealias(^^Fresh))) return 3;
    if (scope_brand_by_rule(^^decltype(generic))) return 4;
    if (scope_brand_by_rule(^^WrapsBrand<Scope const&, 0>)) return 5;
    if (scope_brand_by_rule(^^WrapsBrand<Scope*, 0>)) return 6;
    if (!old_names_brand(^^Option<Ref<int, Scope>>, std::meta::dealias(^^Scope))) return 7;
    return 0;
}
static_assert(first_lost_scope_verdict() == 0);

// The gate of a CallRef callable on the engine (HoldsScopeBrand of
// foundation/core/CallRef.h).  The old walk stands here as an oracle, with the
// lists of the base: it reads the core of each type one time, the type
// arguments of each class, and the bases and the members of each complete
// local class.  The engine form gives its verdict for each type of a corpus of
// closures and local classes.
[[nodiscard]] consteval bool old_holds_scope_brand(std::meta::info root) {
    namespace refl = ::foundation::reflect;
    refl::TypeNodeList pending;
    pending.push_back(refl::TypeNode{root});
    for (std::size_t next = 0; next < pending.size(); ++next) {
        std::meta::info const bare = scope_brand_core_(pending.begin()[next].type);
        if (!std::meta::is_class_type(bare)) continue;
        bool is_read = false;
        for (std::size_t index = 0; index < next; ++index) {
            is_read = is_read || scope_brand_core_(pending.begin()[index].type) == bare;
        }
        if (is_read) continue;
        if (!std::meta::has_identifier(bare) && is_scope_brand_(bare)) return true;
        if (std::meta::has_template_arguments(bare)) {
            std::size_t const count = template_argument_count(bare);
            for (std::size_t index = 0; index < count; ++index) {
                std::meta::info const argument = template_argument_at(bare, index);
                if (std::meta::is_type(argument)) pending.push_back(refl::TypeNode{argument});
            }
        }
        if (!std::meta::is_complete_type(bare) || shows_no_type_(bare)) continue;
        for (refl::TypeNode const& part : refl::member_components_of(refl::TypeNode{bare, true})) {
            pending.push_back(part);
        }
    }
    return false;
}

// The first type of the corpus on which the gate and its oracle disagree, or
// EachVerdictAgrees.
[[nodiscard]] consteval std::meta::info first_hold_disagreement(std::meta::info types) {
    std::meta::info const listed = std::meta::dealias(types);
    std::size_t const count = template_argument_count(listed);
    for (std::size_t index = 0; index < count; ++index) {
        std::meta::info const type = std::meta::dealias(template_argument_at(listed, index));
        if (holds_scope_brand_(type) != old_holds_scope_brand(type)) return type;
    }
    return ^^EachVerdictAgrees;
}

// The corpus: closures that capture a scope brand by value and by reference,
// and a closure of a closure, each a local class whose members the walk reads,
// a local class that reaches itself, and shapes that hold no brand.  The rule
// brand-escape refuses a local class with a member of a fresh or a scope
// brand, so no such class stands here.  The result is the first disagreement,
// or the type of the first verdict of the oracle that does not hold.
[[nodiscard]] consteval std::meta::info first_scope_hold_disagreement() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    using Fresh = CRUCIBLE_FRESH_BRAND;
    Scope scope{};
    int value = 0;
    auto holds_value = [scope]() noexcept { static_cast<void>(scope); };
    auto holds_reference = [&scope]() noexcept { static_cast<void>(scope); };
    auto holds_int = [&value]() noexcept { return value; };
    auto holds_closure = [&holds_reference]() noexcept { holds_reference(); };
    static_cast<void>(holds_value);
    static_cast<void>(holds_int);
    static_cast<void>(holds_closure);
    struct HoldsNoBrand {
        int count = 0;
    };
    struct ReachesItself {
        Option<Ref<ReachesItself, CheckBrand>> next{};
    };
    using HoldCorpus =
        BrandCorpus<decltype(holds_value), decltype(holds_reference), decltype(holds_int), decltype(holds_closure),
                    HoldsNoBrand, ReachesItself, Scope, Scope const*, Scope[2], WrapsBrand<Scope, 0>, Holds<Fresh>,
                    Ref<int, Scope>, Fresh, NamedMarkedCall, Holds<NamedMarkedCall>, int, void (*)() noexcept>;
    if (!old_holds_scope_brand(^^decltype(holds_value)) || !old_holds_scope_brand(^^decltype(holds_closure))) {
        return ^^decltype(holds_value);
    }
    if (!old_holds_scope_brand(^^Scope const*) || old_holds_scope_brand(^^decltype(holds_int))) {
        return ^^decltype(holds_int);
    }
    if (old_holds_scope_brand(^^ReachesItself) || old_holds_scope_brand(^^Holds<NamedMarkedCall>)) {
        return ^^ReachesItself;
    }
    return first_hold_disagreement(^^HoldCorpus);
}
static_assert(first_scope_hold_disagreement() == ^^EachVerdictAgrees,
              std::meta::display_string_of(first_scope_hold_disagreement()));

// The key of one brand.  The statement walks of foundation/core/Choice.h keep
// their verdict under the key class, and walk_statement reads the full type.
// The two give one verdict for each type of the statement checks of Ref.cpp,
// DataAddress.cpp and this file, and for each kind of brand: a named brand, the
// brand of static storage, an epoch brand, a fresh brand and a scope brand.
struct Abstract {
    virtual ~Abstract() = default;
    virtual void act() = 0;
};
struct alignas(64) OverAligned {
    int value = 0;
};
enum class CheckDevice : unsigned char {
    host,
};

// True when the kept walks of the type and the walks of the full type agree.
[[nodiscard]] consteval bool keeps_walks_of(std::meta::info type) {
    StatementWalks const kept = walks_of(type);
    StatementWalks const full = walk_statement(type);
    return kept.doors == full.doors && kept.members == full.members;
}

// The first type of the corpus whose kept walks and full walks disagree, or
// EachVerdictAgrees.
[[nodiscard]] consteval std::meta::info first_statement_disagreement(std::meta::info types) {
    std::meta::info const listed = std::meta::dealias(types);
    std::size_t const count = template_argument_count(listed);
    for (std::size_t index = 0; index < count; ++index) {
        std::meta::info const type = std::meta::dealias(template_argument_at(listed, index));
        if (!keeps_walks_of(type)) return type;
    }
    return ^^EachVerdictAgrees;
}

using StatementCorpus =
    BrandCorpus<Ref<int, CheckBrand>, Ref<int const, CheckBrand>, Ref<Needle, SecondBrand>,
                Ref<Needle const, SecondBrand>, Ref<Abstract, CheckBrand>, Ref<OverAligned const, CheckBrand>,
                Ref<int const, StaticStorageBrand>, Ref<int, EpochOf<MemberTag>>,
                Ref<Ref<int, CheckBrand> const, Unkeyed>, RunAddress, DataAddress<CheckDevice>, Holds<int, CheckBrand>>;
static_assert(first_statement_disagreement(^^StatementCorpus) == ^^EachVerdictAgrees,
              std::meta::display_string_of(first_statement_disagreement(^^StatementCorpus)));

// The same compare for a fresh brand and a scope brand, which are local to the
// function, as a brand of a call site is.
[[nodiscard]] consteval std::meta::info first_fresh_statement_disagreement() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    using Fresh = CRUCIBLE_FRESH_BRAND;
    return first_statement_disagreement(^^BrandCorpus<Ref<int, Fresh>, Ref<int const, Fresh>, Ref<Needle const, Scope>,
                                                      Ref<int, Scope>, Ref<Abstract, Fresh>>);
}
static_assert(first_fresh_statement_disagreement() == ^^EachVerdictAgrees,
              std::meta::display_string_of(first_fresh_statement_disagreement()));

// The verdicts of the corpus, so a compare of two forms that both lost a
// verdict fails too: a Ref of each brand passes the two walks.
static_assert(walk_statement(^^Ref<int const, CheckBrand>).doors == WalkVerdict::admitted);
static_assert(walk_statement(^^Ref<int, CheckBrand>).members == WalkVerdict::admitted);

// The key class of a Ref names KeptVerdictBrand in place of its brand, and
// each Ref of one target has one key class.  Each other type is its own key: a
// class with no mark, a marked class of another shape, a marked class outside
// the base (below), a type that is no class and a class with no arguments.
template <class Target, class Brand, class Third>
struct[[= second_brand_changes_no_part{}]] ThreeArguments final {};
template <class Target, class Brand>
struct[[= second_brand_changes_no_part{}]] TwoArguments final {};
template <class Target, auto Value>
struct[[= second_brand_changes_no_part{}]] ValueArgument final {};
[[nodiscard]] consteval bool keys_each_brand_of_a_ref() {
    using Fresh = CRUCIBLE_FRESH_BRAND;
    using Scope = CRUCIBLE_SCOPE_BRAND;
    std::meta::info const key = std::meta::dealias(^^Ref<int const, KeptVerdictBrand>);
    return brand_free_type_(std::meta::dealias(^^Ref<int const, Fresh>)) == key
        && brand_free_type_(std::meta::dealias(^^Ref<int const, Scope>)) == key
        && brand_free_type_(std::meta::dealias(^^Ref<int const, CheckBrand>)) == key && brand_free_type_(key) == key;
}
static_assert(keys_each_brand_of_a_ref());
template <class Type>
inline constexpr bool is_own_key = brand_free_type_(std::meta::dealias(^^Type)) == std::meta::dealias(^^Type);
static_assert(is_own_key<Holds<int, CheckBrand>> && is_own_key<ThreeArguments<int, CheckBrand, int>>);
static_assert(is_own_key<ValueArgument<int, 4>> && is_own_key<int> && is_own_key<CheckBrand>);
static_assert(is_own_key<Option<Ref<int, CheckBrand>>> && is_own_key<ViewMut<int, CheckBrand>>);
static_assert(!is_own_key<TwoArguments<int, CheckBrand>> && !is_own_key<Ref<int, CheckBrand>>);

// A predicate that states on_unreadable fails closed at a class that the walk
// cannot read: the walk calls on_unreadable with the node of the class in
// place of the stop of the build, and it ends as a hit.  The predicate reads
// each member by value, and it keeps the class of the call.
struct ReadsEachMember {
    std::meta::info unread{};

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        ::foundation::reflect::TypeNodeList const parts = walk.direct_parts(node);
        if (walk.is_stopped()) return true;
        for (::foundation::reflect::TypeNode const& part : parts) {
            if (!part.was_reference) walk.push(WalkNode{part.type, std::meta::info{}, node.region, true});
        }
        return false;
    }

    consteval void on_unreadable(WalkNode const& node) { unread = node.type; }
};
static_assert(unread_class_rule_v<ReadsEachMember> == UnreadClassRule::ends_as_a_hit);
static_assert(unread_class_rule_v<ReachesNeedle> == UnreadClassRule::stops_the_build);
// The class at which the walk of ReadsEachMember from the root stopped, or a
// null reflection when the walk met no hit.
template <class Root>
[[nodiscard]] consteval std::meta::info class_that_stops() {
    ReadsEachMember predicate{};
    TypeWalk walk{^^Root, unread_class_rule_v<ReadsEachMember>};
    walk.push_reached(^^Root, WalkRegion::first);
    return drain_walk_(walk, predicate) ? predicate.unread : std::meta::info{};
}
// A class that the unit only declares, and a class whose state reflection
// does not show, such as a class that holds only an unnamed bit-field.
struct DeclaredOnly;
struct ShowsNoState {
    unsigned int : 32;
};
struct HoldsShowsNoState {
    int count = 0;
    ShowsNoState hidden{};
};
static_assert(class_that_stops<DeclaredOnly>() == ^^DeclaredOnly);
static_assert(class_that_stops<HoldsShowsNoState>() == ^^ShowsNoState);
static_assert(class_that_stops<HoldsNeedle>() == std::meta::info{} && class_that_stops<Ring>() == std::meta::info{});
// The kept answer of such a root is a hit, so a gate from the kept answers
// answers no there.
static_assert(kept_walk_v<ReadsEachMember, WalkRegion::first, DeclaredOnly>);
static_assert(!is_clear_named_root_<ReadsEachMember>(^^HoldsShowsNoState, WalkRegion::first));
static_assert(is_clear_named_root_<ReadsEachMember>(^^HoldsNeedle, WalkRegion::first));

// The values that a class holds in its own bytes: a member, a base, the element
// of an array and of a union, and the value of a class that keeps it in an array
// of bytes.  A pointer and a reference hold none.
struct HoldsNeedleValue {
    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        if (node.type == ^^Needle) return true;
        if (std::meta::is_array_type(node.type)) {
            walk.push_reached(std::meta::remove_all_extents(node.type), node.region);
        } else if (is_class_or_union_(node.type)) {
            list_held_values_(walk, node, PlainPartRule::lists);
        }
        return false;
    }
};
template <class Root>
inline constexpr bool holds_needle_value = !is_clear_named_root_<HoldsNeedleValue>(^^Root, WalkRegion::first);
// The rule skips leaves a plain part out: Needle and Holds<Needle> are plain
// classes, and a class that states secret_payload is none.
struct HoldsSecretMark {
    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        if (!is_class_or_union_(node.type)) return false;
        if (node.type == ^^Needle || ::foundation::reflect::carries_annotation(node.type, ^^secret_payload))
            return true;
        list_held_values_(walk, node, PlainPartRule::skips);
        return false;
    }
};
struct[[= secret_payload{}]] MarkedNeedle {
    int value = 0;
};
static_assert(is_clear_named_root_<HoldsSecretMark>(^^Holds<Holds<Needle>>, WalkRegion::first));
static_assert(!is_clear_named_root_<HoldsSecretMark>(^^Holds<Holds<MarkedNeedle>>, WalkRegion::first));
static_assert(!is_clear_named_root_<HoldsSecretMark>(^^Immortal<MarkedNeedle>, WalkRegion::first));
class SlotRole final {};
static_assert(holds_needle_value<Holds<Needle>> && holds_needle_value<Holds<Holds<Needle>[2]>>);
static_assert(holds_needle_value<FixedArray<Needle, 2>> && holds_needle_value<FixedList<Needle, 2>>);
static_assert(holds_needle_value<Option<Needle>> && holds_needle_value<OneOf<Other, Needle>>);
static_assert(holds_needle_value<HandoffSlot<Needle, Other, SlotRole>> && holds_needle_value<Immortal<Needle>>);
static_assert(!holds_needle_value<Holds<Needle*>> && !holds_needle_value<Holds<Needle&>>);
static_assert(!holds_needle_value<Box<Needle>> && !holds_needle_value<Immortal<Other>>);
// The owner that a payload_cell names beside its value is no value of the cell.
static_assert(!holds_needle_value<HandoffSlot<Other, Needle, SlotRole>>);

// The class of a lambda and a class with no name have one shape for a walk.  Only the first
// one is a lambda: with a capture or none, generic, mutable, or with its own object as a
// parameter.
template <class Closure>
consteval bool is_a_lambda(Closure const& /*lambda*/) {
    return is_closure_class_(^^Closure) && is_lambda_class_(^^Closure);
}
consteval bool is_each_lambda_a_lambda() {
    int const number = 1;
    return is_a_lambda([]() noexcept {}) && is_a_lambda([number]() noexcept { return number; })
        && is_a_lambda([&number]() noexcept { return number; })
        && is_a_lambda([calls = 0]() mutable noexcept { return ++calls; })
        && is_a_lambda([number](auto const& other) noexcept { return number + other; })
        && is_a_lambda([number](this auto const& /*self*/) noexcept { return number; });
}
static_assert(is_each_lambda_a_lambda());
struct TakesANumber {
    int number = 0;
    explicit constexpr TakesANumber(int given) noexcept : number(given) {}
};
struct HoldsClassesWithNoName {
    struct {
        int number = 0;
        int operator()() const noexcept { return number; }
    } open{};
    class {
        int number_ = 0;

    public:
        int operator()() const noexcept { return number_; }
    } closed{};
    struct {
        int operator()() const noexcept { return number_; }

    protected:
        int number_ = 0;
    } guarded{};
    struct : Other {
        int operator()() const noexcept { return 0; }
    } derived{};
    // As a lambda with no capture, each of these two is no aggregate and has no member
    // of its own.
    struct : private Other {
        int operator()() const noexcept { return 0; }
    } with_a_private_base{};
    struct : TakesANumber {
        using TakesANumber::TakesANumber;
        int operator()() const noexcept { return number; }
    } with_constructors_of_its_base{1};
};
template <class Class>
inline constexpr bool has_only_the_shape =
    is_closure_class_(std::meta::dealias(^^Class)) && !is_lambda_class_(std::meta::dealias(^^Class));
static_assert(has_only_the_shape<decltype(HoldsClassesWithNoName::open)>);
static_assert(has_only_the_shape<decltype(HoldsClassesWithNoName::closed)>);
static_assert(has_only_the_shape<decltype(HoldsClassesWithNoName::guarded)>);
static_assert(has_only_the_shape<decltype(HoldsClassesWithNoName::derived)>);
static_assert(has_only_the_shape<decltype(HoldsClassesWithNoName::with_a_private_base)>);
static_assert(has_only_the_shape<decltype(HoldsClassesWithNoName::with_constructors_of_its_base)>);
static_assert(!is_lambda_class_(^^Needle) && !is_lambda_class_(^^Holds<int>) && !is_lambda_class_(^^int));

}  // namespace detail::type_walk_checks

}  // namespace foundation::core

// A class outside the base that states the mark of the key of one brand is its
// own key, so the engine trusts the mark only in the base.
namespace type_walk_outside_checks {

struct OutsideBrand final {};
template <class Target, class Brand>
struct[[= ::foundation::core::detail::second_brand_changes_no_part{}]] MarkedOutside final {};
static_assert(::foundation::core::detail::brand_free_type_(^^MarkedOutside<int, OutsideBrand>)
              == ^^MarkedOutside<int, OutsideBrand>);

}  // namespace type_walk_outside_checks
