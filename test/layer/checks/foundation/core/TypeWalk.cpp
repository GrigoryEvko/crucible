// The compile-time checks of foundation/core/TypeWalk.h.

#include <foundation/core/TypeWalk.h>

#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Link.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>

namespace foundation::core {

namespace detail::type_walk_checks {

struct Needle {
    int value = 0;
};
struct Other {
    int value = 0;
};
struct CheckBrand final {};

// A class with parts of the given types.  A member of the type int is a leaf,
// which no walk reads.
template <class First, class Second = int, class Third = int>
struct Holds {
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
    Held held_;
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

// A predicate that only names types: the brand at a depth of the template
// arguments.  push_named asks nothing of a type, so a tag that the unit only
// declares is a node like each other.  The verdict is the verdict of
// names_brand of foundation/core/Choice.h.
template <class... Args>
struct NamesArguments;
struct DeclaredTag;
struct NamesBrand {
    std::meta::info brand{};

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        namespace refl = ::foundation::reflect;
        if (node.type == brand) return true;
        for (refl::TypeNode const& argument : refl::argument_components_of(refl::TypeNode{node.type, false})) {
            if (!argument.is_value_argument) walk.push_named(argument.type, node.region);
        }
        return false;
    }
};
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
// body of build_fixed_array of foundation/core/Array.h.  The rows after them
// are the walk of the arguments of build_at of that header.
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
    Part part;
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

struct Slot {
    int value = 0;
    int twice = 0;
};
using Slots = FixedArray<Slot, 4>;
struct SlotOwner {
    Slots slots{};
};
struct SlotPair {
    Slot left{};
    Slot right{};
};
struct DeepOwner {
    SlotOwner owner{};
};
struct Unrelated {
    int seed = 0;
};
struct HoldsLong {
    long count = 0;
};
struct HoldsUnrelated {
    Unrelated inner{};
    long count = 0;
};
template <class Given>
inline constexpr bool reaches = reaches_array_part_(^^Given, ^^Slot, std::meta::dealias(^^Slots));
template <class Given>
inline constexpr bool reaches_int = reaches_array_part_(^^Given, ^^int, std::meta::dealias(^^Ints));

static_assert(reaches<Slot> && reaches<Slot&> && reaches<Slot const&> && reaches<Slot*> && reaches<Slot const*>);
static_assert(reaches<View<Slot>> && reaches<View<Slot const>> && reaches<Ref<Slot, CheckBrand>>);
static_assert(reaches<ViewMut<Slot, CheckBrand>> && reaches<Slots&> && reaches<Slots const&> && reaches<Slots*>);
static_assert(reaches<SlotOwner&> && reaches<Holds<Slots&>&> && reaches<SlotPair&> && reaches<Holds<Slot*>&>);
static_assert(reaches<SlotOwner*> && reaches<View<SlotOwner>> && reaches<Ref<SlotOwner, CheckBrand>>);
static_assert(reaches<Holds<Slot>&> && reaches<Holds<Slots>> && reaches<RefMut<Slot, CheckBrand>>);
static_assert(!reaches<Unrelated&> && !reaches<int> && !reaches<int&> && !reaches<DeepOwner&>);
static_assert(!reaches<Holds<SlotOwner>&> && !reaches<Slot**> && !reaches<Slot[2]>);
static_assert(!reaches<Link<Slot, CheckBrand>> && !reaches<Box<Slot>&> && !reaches<Option<Slot>&>);
static_assert(!reaches<FixedList<Slot, 8>&>);
// An element that is a leaf type: the walk of main refuses the type by value
// and a class with a direct member of it.
static_assert(reaches_int<int> && reaches_int<int&> && reaches_int<int const&> && reaches_int<View<int>>);
static_assert(reaches_int<Unrelated&> && reaches_int<Slot&> && reaches_int<Unrelated*>);
static_assert(!reaches_int<long> && !reaches_int<HoldsLong&> && !reaches_int<HoldsUnrelated&>);

}  // namespace detail::type_walk_checks

}  // namespace foundation::core
