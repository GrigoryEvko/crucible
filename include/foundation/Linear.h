#pragma once

// The linear marker of the base, and the vocabulary of its doors.
//
// A resource is a linear value: each path uses it exactly one time.  A
// class tells that its values are linear with one P3394 annotation:
//
//     class [[= ::foundation::linear::linear{}]] Token { ... };
//
// Reflection reads the annotation through std::meta::annotations_of.  The
// quarantine plugin can read the same annotation in the tree of GCC.
// There, each annotation is an attribute, and its value has the type of
// the annotation.  So the trait of this header and the rules of the plugin
// that phase A of misc/12_10_2026_linear.md adds read one fact.  No macro
// writes the annotation, so a build with no plugin reads it too.
//
// A class template whose instances are linear only for some arguments
// writes linear_when<CONDITION> in place of linear{}.  An instance whose
// condition is false carries the inert value not_linear{}.
//
// A class is linear when it carries the annotation, or when it can move
// and it holds a linear base, a linear member or an array of linear
// elements by value.  A union counts as a class.  A class that cannot move
// is not linear by its members, because no move can consume it: its
// destructor is the door at the end of its scope.  A pointer, a reference
// and a template argument hold no value, so they make no class linear.
//
// A marked class has the shape of a linear class, and the trait refuses a
// marked class without it.  The class is not trivially copyable, so
// std::bit_cast refuses it and a move of an Option copies no bytes of it.
// It is not copy constructible, and its move constructor and destructor
// do not throw.  A user-provided move assignment, or the member
// foundation::lifetime::byte_seal, gives the first fact.  The move
// constructor and the destructor can stay trivial, so the ABI passes the
// class in registers.
//
// Each exit from linearity is a named door.  The annotations of this
// header name the doors: drop_door and detach_door on a function, and
// scope_end_door on a class whose destructor releases its resource.  The
// annotation once_door marks a function that owns a closure and calls it one
// time, such as call_once, the one door of a closure that moves a linear
// capture out.  The annotation lent_door marks a function that calls a body
// that its caller lends, such as call_lent, the one door through which a door
// of the base calls a body of its caller, call_lent_with_made, its form for an
// argument with no move, and lend_kept, the check of a door that keeps a body
// and calls it later.  The door exchange is the one move out of a linear value
// that a function borrows by a reference that is not const.  The door
// end_unrun_body is the one end of a body that no door called and that holds
// a linear value by value, with the reason of the caller.  The
// annotation authority marks a class whose value conveys an authority,
// which the gate of foundation/effects/Computation.h reads.  The annotation
// binding_hook marks the hook get<I> of a structured binding, such as the
// hook of foundation/core/Record.h.  Only the initializer of a name of a
// binding calls such a function, and the rule binding-hook of the plugin
// refuses each other call.  The annotation borrow_match marks the match of a
// sum that gives each arm a reference into the payload, such as the match of
// a const Option.  Such a match calls each arm through the arm door call_arm
// of foundation/core/DoorGates.h, which carries the annotation arm_door and
// refuses an arm that reaches a writer of the sum.  The rule borrow-match of
// the plugin refuses the routes that no type sees: a write of a static sum in
// an arm, and a write of the range in the body of a range loop over a sum.
// The annotation sum marks a sum class, and the annotations empties, fills,
// tests_full and tests_empty mark the members that change or test the empty
// state of a sum.  The rule
// must-consume reads them, and it refuses a linear sum that ends with a
// payload that no consumer took.
//
// The trait reads a closure as a class: the sixth GCC patch shows the field
// of each capture, so a closure that holds a linear value by copy is linear.
// What the trait does not see, stated rather than implied: a value behind
// type erasure, and a linear member of a union in a class that writes its own
// move.  The union alone cannot move, so it is not linear by its members.

#include <foundation/BorrowStatement.h>
#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/ReflectionList.h>
#include <foundation/reflect/Refusal.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstdint>
#include <meta>
#include <type_traits>

namespace foundation::linear {

// The annotation of a linear class.
struct linear final {};

// The value of linear_when<false>: an annotation that marks nothing.
struct not_linear final {};

// The annotation of a linear class whose end with no consume is a defect,
// such as a live fixy::Linear<T>, whose tracker reports the open obligation.
// Such a class marks no end of its own (marks_own_end), so no door that ends
// a value ends it, such as drop or end_unrun_body.  It ends only at its own
// consumer.
struct owes_consume final {};

// The value of owes_consume_when<false>: an annotation that marks nothing.
struct owes_no_consume final {};

// The annotation of a class whose value conveys an authority, such as a
// permission token.
struct authority final {};

// The annotation of a function that ends a linear value and reports
// nothing.
struct drop_door final {};

// The annotation of a function that ends a linear value with a reason.
struct detach_door final {};

// The annotation of a class whose value can end at the end of its scope with
// no other door: its destructor releases its resource, or its grade lets the
// value go with no use.  The end of the scope of a value of the class is then
// its named door.  So a linear class with this annotation has the grade [0, 1]
// of foundation/algebra/lattices/QttSemiring.h, and a linear class without it
// has the grade 1: the rule must-consume refuses a second use of either, and
// it asks for the first use only of the second.
struct scope_end_door final {};

// The value of scope_end_door_when<false>: an annotation that marks nothing.
struct no_scope_end_door final {};

namespace detail {

// The annotation of the class LoanKey of foundation/core/Frame.h alone.  The
// end of the scope of a key is its door, so a body that borrows a key hides
// no consume of it (borrows_linear_to_consume).  A keyed owner states
// loan_key_mark of foundation/core/LoanKeyTrait.h, and not this annotation.
struct loan_key_class_ final {};

}  // namespace detail

// The annotation of a function that owns a closure and calls it one time,
// such as call_once.  The rule must-consume reads a call of such a function
// as one call of the closure, and the end of the closure after it.
struct once_door final {};

// The annotation of a function that calls a body that its caller lends, such
// as call_lent.  Its constraint states HoldsNoLinearValue on the body, so a
// door that calls its body through such a function needs no gate of its own,
// and the rule must-consume reads no body at such a call.
struct lent_door final {};

// The annotation of call_arm of foundation/core/DoorGates.h, the one door
// through which a borrow match calls an arm that gets a reference into its
// receiver.
struct arm_door final {};

// The annotation of a function of the base that reaches a payload in storage
// that it owns, or in its erased frame.  The rule must-consume reads a call of
// such a function on the way to a move, and a move in its body, as no move out
// of a borrow.  The rule trusts the annotation only in a base file.
struct moves_own_storage final {};

// The annotation of a door of the base whose body gives its object and a
// borrow of the same object to one call, such as a frame door that holds an
// owner and lends its run.  The door keeps the two names apart by its own
// construction.  The kind two-names of the rule view-escape reads no call in
// the body of such a door.  The rule trusts the annotation only in a base file.
struct two_names_door final {};

// The annotation of a member of a binding class that empties the binding, such
// as unbind() of foundation/ChannelBinding.h.  The kind moved-use of the rule
// view-escape reads a call of such a member on a part of an object as the end of
// the whole object, so a consuming member that unbinds its handle and moves no
// whole object leaves the handle moved from.  The rule trusts the annotation
// only in a base file.
struct unbinds_holder final {};

// The annotation of a member of a container that ends each element of its
// object, such as clear() of a FixedList.  After the call the container holds
// no element, so it holds no borrow that an element held.  The kind
// stale-borrow of the rule view-escape reads a call of such a member as the end
// of each loan that the local of its object holds, as a store of an empty value
// gives.  The annotation is true only for a member that ends each element: a
// member that keeps an element, or a container that holds a borrow outside its
// elements, does not carry it.  The step of a cursor carries it when the cursor
// names no element after one step, such as operator++ of an OptionCursor.  Then a
// range loop has at most one turn, and the rule reads its body one time.  The rule
// trusts the annotation only in a base file.
struct empties_holder final {};

// The annotation of a member of a container that keeps its elements in its own
// bytes, when the member ends an element or moves one to a different place, such as
// take_last(), remove() and insert() of a FixedList.  A View of the elements that is
// older than the call then has a wrong count or reads a different element.  No
// storage ends there, so no tool of the run time sees it.  The kind stale-borrow of
// the rule view-escape reads a call of such a member as the end of each View and each
// Ref of an element.  A Ref of the whole container reads its new state and stays
// valid.  A member that only adds an element after the last one, such as append(),
// moves nothing and does not carry the annotation.  The rule trusts the annotation
// only in a base file.
struct displaces_elements final {};

// The annotations of the two doors at the end of a list, such as append() and
// take_last() of a FixedList.  adds_last_element takes its one argument by a value and
// puts it after the last element while the list has room.  A full list gives the
// argument back when the result stores it, and else the argument ends with the call.
// takes_last_element gives the last element out in its result, and an empty list gives
// none.  Neither door ends, moves or reads a different element.  The maximum
// of the list is the one integral argument of its template, and a list whose bytes are
// all zero is empty.  The kind stale-borrow of the rule view-escape counts the elements
// of a local list with these two annotations and with empties_holder.  So it knows which
// owner a take gives out.  The rule trusts the annotations only in a base file.
struct adds_last_element final {};
struct takes_last_element final {};

// The annotation of the hook get<I> of a structured binding.  A direct call
// on an rvalue moves one part out and drops the other parts.
struct binding_hook final {};

// The annotation of a match that gives each arm a reference into the
// payload of the sum.  A write of the sum in an arm ends that payload.  The
// loop door begin() of an Option carries it too, and the body of the loop
// is then such an arm.
struct borrow_match final {};

// The annotation of a sum class: a class that holds one of some
// alternatives, such as an Option, a Result or a OneOf.  A linear instance
// gives its linear alternative out only through a consumer.  So the rule
// must-consume refuses each linear instance that ends with no consume, and
// each temporary of one that the code discards, in each build.
struct sum final {};

// The annotations of the empty state of a sum, such as the state "no value"
// of an Option.  The rule must-consume reads them, so an empty Option of a
// linear payload can end with no consume.  empties marks a constructor that
// builds an empty sum, and a member after which the sum is empty, such as
// take.  fills marks a member after which the sum holds a payload, such as
// fill and replace, and a static member that builds a full sum, such as
// some.  tests_full marks a const member that gives true when the sum holds
// a payload, and tests_empty a const member that gives true when the sum is
// empty.  needs_empty marks a member that ends the process on a full sum,
// such as fill and expect_none, and needs_full a member that ends the
// process on an empty sum, such as expect.  The rule refuses such a call on
// a sum whose content it knows, so the run-time check stays only for a sum
// whose content the rule does not know.
//
// The kind moved-use of the rule view-escape reads tests_full and tests_empty
// too.  A member of a base file that carries one of them is a state test, and
// its object is no use of a moved-from or unbound object.  So is_bound() of
// foundation/ChannelBinding.h carries tests_full, although a binding is no sum.
struct empties final {};
struct fills final {};
struct tests_full final {};
struct tests_empty final {};
struct needs_empty final {};
struct needs_full final {};

// The annotation value of a class template whose instances are linear
// only for some arguments.
template <bool IsLinear>
inline constexpr auto linear_when = not_linear{};

template <>
inline constexpr auto linear_when<true> = linear{};

// The annotation value of a class template whose instances owe a consume at
// their end only for some arguments, such as the grade One of fixy::Qtt.
template <bool OwesConsume>
inline constexpr auto owes_consume_when = owes_no_consume{};

template <>
inline constexpr auto owes_consume_when<true> = owes_consume{};

// The annotation value of a class template whose instances can end at the end
// of their scope only for some arguments, such as the grade AtMostOne of
// fixy::Qtt.
template <bool EndsAtScope>
inline constexpr auto scope_end_door_when = no_scope_end_door{};

template <>
inline constexpr auto scope_end_door_when<true> = scope_end_door{};

// True when the class or union carries the annotation linear.
[[nodiscard]] consteval bool is_marked_linear(std::meta::info type) {
    const std::meta::info bare = ::foundation::reflect::bare_type(type);
    if (!std::meta::is_class_type(bare) && !std::meta::is_union_type(bare)) return false;
    return ::foundation::reflect::carries_annotation(bare, ^^linear);
}

// True when the marked class has the shape of a linear class.
[[nodiscard]] consteval bool has_linear_shape(std::meta::info type) {
    const std::meta::info bare = ::foundation::reflect::bare_type(type);
    return !std::meta::is_trivially_copyable_type(bare) && !std::meta::is_copy_constructible_type(bare)
        && std::meta::is_nothrow_move_constructible_type(bare) && std::meta::is_nothrow_destructible_type(bare);
}

// True when the end of the scope of a value of the class is a door: the class
// carries scope_end_door.  A holder that cannot move needs such an end, or a
// door at the end of each linear part (ends_at_scope_door).  The rule
// linear-containment of the quarantine plugin also reads a destructor with the
// annotation drop_door, detach_door or once_door as the door of its class.
// The trait reads no destructor, because a read of the members of a class
// reads its namespace for the walk units of the checks.  Complexity: constant.
[[nodiscard]] consteval bool has_scope_door(std::meta::info type) {
    const std::meta::info bare = ::foundation::reflect::bare_type(type);
    return std::meta::is_class_type(bare) && ::foundation::reflect::carries_annotation(bare, ^^scope_end_door);
}

// True when the class is a class of the standard library: the outermost
// scope of the class below the global namespace is the namespace std or
// __gnu_cxx.  The trait refuses each such class that holds a linear part by
// value, because a class of the library can drop the part with no door.  The
// rule linear-containment of the quarantine plugin refuses the same classes
// in a declaration (library-holder).  Complexity: linear in the depth of the
// scopes of the class.
[[nodiscard]] consteval bool is_class_of_the_library(std::meta::info bare) {
    std::meta::info outermost = std::meta::dealias(bare);
    while (std::meta::has_parent(outermost) && std::meta::parent_of(outermost) != ^^::) {
        outermost = std::meta::parent_of(outermost);
    }
    return std::meta::is_namespace(outermost)
        && (::foundation::reflect::has_identifier_named(outermost, "std")
            || ::foundation::reflect::has_identifier_named(outermost, "__gnu_cxx"));
}

[[nodiscard]] consteval bool is_linear_type(std::meta::info type);

// True when the end of the scope of a linear part is a door: its class carries
// scope_end_door, or it is linear only by its parts and the end of each linear
// part is a door.  A class that marks itself linear and carries no
// scope_end_door ends at no door, also with a door destructor.  The rule
// linear-containment of the quarantine plugin reads the same test, and it also
// reads a scope_end_door class that holds a linear sum as no door.
// Complexity: linear in the parts that the walk reaches by value.
[[nodiscard]] consteval bool ends_at_scope_door(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    const std::meta::info bare = refl::bare_type(std::meta::remove_all_extents(refl::bare_type(type)));
    if (!std::meta::is_class_type(bare)) return false;
    if (refl::carries_annotation(bare, ^^scope_end_door)) return true;
    if (is_marked_linear(bare)) return false;
    for (const refl::TypeNode& part : refl::member_components_of(refl::TypeNode{bare, true})) {
        if (part.is_held_by_value && is_linear_type(part.type) && !ends_at_scope_door(part.type)) return false;
    }
    return true;
}

// True when a value of a class that holds a linear part can copy.  The copy of
// the part is deleted, so the implicit copy of the class and a defaulted one
// are deleted too.  A constructor template never wins over the deleted copy
// for a const argument of the class.  So the traits answer yes only for a
// user-provided copy that the instance satisfies, from outside the class.
// Complexity: constant.
[[nodiscard]] consteval bool has_live_copy(std::meta::info bare) {
    return std::meta::is_copy_constructible_type(bare) || std::meta::is_copy_assignable_type(bare);
}

// True when the type is linear, by its annotation or by its parts.  A
// marked class without the shape of a linear class stops the build here,
// so no reader of the trait gets an answer for it.  Two holders of a linear
// part stop the build here too.  A class that cannot move, and whose end and
// the end of some linear part are no door, pins that part, so no code can end
// it.  A class that can copy makes a second holder with no move of its part.
// A union that cannot move is no holder: its owner picks the active member.
// A class of the standard library that holds a linear part stops the build
// too (is_class_of_the_library).
// Complexity: linear in the number of bases and members that the type holds
// by value.
[[nodiscard]] consteval bool is_linear_type(std::meta::info type) {
    const std::meta::info bare = ::foundation::reflect::bare_type(type);
    if (std::meta::is_array_type(bare)) return is_linear_type(std::meta::remove_all_extents(bare));
    if (!std::meta::is_class_type(bare) && !std::meta::is_union_type(bare)) return false;
    if (::foundation::reflect::carries_annotation(bare, ^^linear)) {
        if (!has_linear_shape(bare)) {
            ::foundation::reflect::refuse_at_compile_time(
                u8"linear: a class carries the annotation linear and does not have the shape "
                u8"of a linear class.  Make it move-only with a move constructor and a "
                u8"destructor that do not throw, and give it a user-provided move "
                u8"assignment so that it is not trivially copyable.",
                bare);
        }
        return true;
    }
    const bool can_move = std::meta::is_move_constructible_type(bare);
    if (!can_move && std::meta::is_union_type(bare)) return false;
    bool has_linear_part = false;
    bool has_part_with_open_end = false;
    for (const ::foundation::reflect::TypeNode& part :
         ::foundation::reflect::member_components_of(::foundation::reflect::TypeNode{bare, true})) {
        if (!part.is_held_by_value || !is_linear_type(part.type)) continue;
        has_linear_part = true;
        if (can_move) break;
        has_part_with_open_end = has_part_with_open_end || !ends_at_scope_door(part.type);
    }
    if (!has_linear_part) return false;
    if (is_class_of_the_library(bare)) {
        ::foundation::reflect::refuse_at_compile_time(
            u8"linear: a class of the standard library holds a linear part by value.  The "
            u8"class can drop the part with no door, as a reset, a clear or an assignment "
            u8"does.  Hold the part in a class of the base: Option, Result, Record, OneOf "
            u8"or FixedList.",
            bare);
    }
    if (!can_move) {
        if (has_part_with_open_end && !has_scope_door(bare)) {
            ::foundation::reflect::refuse_at_compile_time(
                u8"linear: a class holds a linear part by value, it cannot move, and the end "
                u8"of its scope is no door, so no code can end that part.  Give the class a "
                u8"move constructor or the annotation scope_end_door.",
                bare);
        }
        return false;
    }
    if (has_live_copy(bare)) {
        ::foundation::reflect::refuse_at_compile_time(
            u8"linear: a class holds a linear part by value and has a copy constructor or a "
            u8"copy assignment that is not deleted.  The copy makes a second holder with no "
            u8"move of the linear part.  Delete the copy.",
            bare);
    }
    return true;
}

// True when T is linear.  The trait reads the type with its cv-qualifiers
// and its reference removed, and the type must be complete.  Only a
// translation unit that reads the trait evaluates it.  A gate reads the
// function is_linear_type, because no unit can specialize a function that
// is not a template.
template <class T>
inline constexpr bool is_linear_v = is_linear_type(^^T);

// A linear value that a door can take: an object of a linear type, not
// const, passed as an rvalue.
template <class T>
concept LinearValue = !std::is_reference_v<T> && !std::is_const_v<T> && is_linear_type(^^T);

// True when the class TYPE has a door that consumes a const object: a member
// function with the qualifier const&& that is not deleted, or a mutable
// field, in the class, a base or a member that it holds by value.  The rule
// linear-capture of the quarantine plugin reads the same test.  The walk sees
// no qualifier of a member template.  It does not go into a base or a part
// that is a specialization of a class template: the question whether a
// defaulted member of such a class is deleted instantiates that member, and
// the member can name a class that the unit only declares, as a View of it
// does.  So the walk reads the class itself, and each base and part of it
// that is no specialization.  Complexity: linear in the members of the
// classes that the walk reaches by value.
[[nodiscard]] consteval bool consumes_through_const(std::meta::info type) {
    const std::meta::info bare = std::meta::remove_all_extents(::foundation::reflect::bare_type(type));
    if (!std::meta::is_class_type(bare) || !std::meta::is_complete_type(bare)) return false;
    const auto is_const_rvalue_door = [](std::meta::info member) consteval {
        return std::meta::is_function(member) && !std::meta::is_static_member(member)
            && std::meta::is_rvalue_reference_qualified(member) && std::meta::is_const(member)
            && !std::meta::is_deleted(member);
    };
    if (::foundation::reflect::find_member(bare, std::meta::access_context::unchecked(), is_const_rvalue_door)
        != std::meta::info{})
        return true;
    for (const ::foundation::reflect::TypeNode& part :
         ::foundation::reflect::member_components_of(::foundation::reflect::TypeNode{bare, true})) {
        if (part.is_mutable) return true;
        const std::meta::info held = std::meta::remove_all_extents(part.type);
        if (!part.was_reference && std::meta::is_class_type(held) && !std::meta::has_template_arguments(held)
            && consumes_through_const(held))
            return true;
    }
    return false;
}

// True for a LoanKey of each brand, with its cv-qualifiers and its reference
// removed: the class carries the annotation detail::loan_key_class_.  The
// borrow types of foundation/core refuse such an element, so no body keeps a
// borrow of a key past the frame that lent it.  A raw pointer to a key stays
// open inside the base: no rule refuses it there.  Outside the base the rule
// quarantine refuses each raw pointer.  A class that is not complete is no
// key.  Complexity: linear in the annotations of the class.
[[nodiscard]] consteval bool is_loan_key_class(std::meta::info type) {
    const std::meta::info bare = std::meta::dealias(std::meta::remove_cvref(type));
    return std::meta::is_class_type(bare) && std::meta::is_complete_type(bare)
        && ::foundation::reflect::carries_annotation(bare, ^^detail::loan_key_class_);
}

// The answer of consumes_through_const for one class, so each class costs one
// walk in a unit.
template <class T>
inline constexpr bool consumes_through_const_v = consumes_through_const(^^T);

// True when a body can consume the object of a borrow that it holds: the
// object is a complete linear class that is no loan key, and the borrow is not
// const, or the class consumes a const object.  OBJECT has no cv-qualifier
// and no extent.  A loan key ends at the end of its scope, so a body hides no
// consume of it.  The test judges no class of the standard library:
// is_linear_type stops the build at such a class with a linear part, and each
// gate that takes one by value reads it.  The linearity comes from
// is_linear_v, so each type costs one walk in a unit.
[[nodiscard]] consteval bool can_consume_borrowed(std::meta::info object, bool is_const_borrow) {
    if (!std::meta::is_class_type(object) && !std::meta::is_union_type(object)) return false;
    if (!std::meta::is_complete_type(object) || is_class_of_the_library(object)) return false;
    // A const borrow only reads, unless its class consumes a const object.
    // That walk reads no trait of a special member, so it instantiates no
    // member of a part that the unit cannot complete.  The walk of linearity
    // can instantiate such a member, so it comes after.
    if (is_const_borrow && !std::meta::extract<bool>(std::meta::substitute(^^consumes_through_const_v, {object}))) {
        return false;
    }
    return std::meta::extract<bool>(std::meta::substitute(^^is_linear_v, {object})) && !is_loan_key_class(object);
}

// True when the class PART states a borrow of an object that a holder of a
// PART can consume (can_consume_borrowed).  The target comes from the
// statement of the borrow (borrow_target_of of foundation/BorrowStatement.h).
// A class of the standard library states no borrow of the base.
// Complexity: linear in the annotations and the template arguments of the
// class.
[[nodiscard]] consteval bool is_consumable_borrow(std::meta::info part) {
    if (!std::meta::is_complete_type(part) || !::foundation::reflect::has_annotations(part)
        || is_class_of_the_library(part))
        return false;
    const ::foundation::transfer::detail::BorrowTarget borrow = ::foundation::transfer::detail::borrow_target_of(part);
    return borrow.is_found
        && can_consume_borrowed(
               std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(borrow.node.type))),
               borrow.node.was_const);
}

// The answer of is_consumable_borrow for one class, so each class of a member
// by value costs one read in a unit.  A member by value has a complete class.
template <class Part>
inline constexpr bool is_consumable_borrow_v = is_consumable_borrow(^^Part);

// True when a member of the class of a body borrows a linear object that the
// body can consume (can_consume_borrowed).  Two members borrow an object: a
// reference, as a capture by reference of a lambda (the sixth GCC patch), and
// a member by value whose class states a borrow, as a Ref or a View that is
// not const.  The target of such a class comes from its statement
// (borrow_target_of of foundation/BorrowStatement.h).  The rule
// linear-capture of the quarantine plugin reads the test of a reference at
// the place of each closure.  The test judges only a complete class or union.
// It reads no raw pointer member: the rule quarantine refuses a raw pointer
// outside the base, and the base owns each pointer inside it.  Complexity:
// linear in the members and the annotations of the class, and one walk of
// each new target type.
[[nodiscard]] consteval bool borrows_linear_to_consume(std::meta::info body) {
    const std::meta::info bare = ::foundation::reflect::bare_type(body);
    if (!std::meta::is_class_type(bare) && !std::meta::is_union_type(bare)) return false;
    if (!std::meta::is_complete_type(bare)) return false;
    for (const ::foundation::reflect::TypeNode& part :
         ::foundation::reflect::member_components_of(::foundation::reflect::TypeNode{bare, true})) {
        const std::meta::info object =
            std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(part.type)));
        if (part.was_reference) {
            if (can_consume_borrowed(object, part.was_const)) return true;
        } else if (std::meta::is_class_type(object)
                   && std::meta::extract<bool>(std::meta::substitute(^^is_consumable_borrow_v, {object}))) {
            return true;
        }
    }
    return false;
}

// The body of an element door or a frame door holds no linear value by
// value, and no reference to a linear value that it can consume.  The door
// calls the body, and a call is no consume, so a linear capture would end
// with the body after the call, where no rule reads it.  A consume through a
// reference capture is a consume that no rule of the caller reads.  The
// caller keeps the linear value as a local, the body reads it with a capture
// by const reference or takes it as a parameter, and the caller consumes it
// after the door, by the result of the body.  Each such door has a deleted
// twin that refuses such a body.  A
// class with a trivial copy constructor holds no linear value, because the
// copy of a linear value is deleted, so the test reads that trait first and
// walks the parts only for each other class.
template <class Body>
concept HoldsNoLinearValue =
    (std::is_trivially_copy_constructible_v<std::remove_cvref_t<Body>> || !is_linear_type(^^std::remove_cvref_t<Body>))
    && !borrows_linear_to_consume(^^std::remove_cvref_t<Body>);

// The reason of the deleted twin of each element door and frame door, for a
// body that holds a linear value, or a reference that can consume one
// (HoldsNoLinearValue).
#define CRUCIBLE_LINEAR_BODY_REFUSAL                                                                                \
    "the body holds a linear value by value, and the door calls it with no consume: keep the linear value a local " \
    "of the caller, and let the body capture it by const reference or take it as a parameter.  A capture by a "     \
    "reference that is not const holds the value too, because the body can consume it through the capture: "        \
    "consume it in the caller after the door, by the result of the body"

// The lent call tests.  A door of the base that tests whether it can call a
// body of its caller states one of them, and no trait of the standard
// library, so each body that it tests holds no linear value
// (HoldsNoLinearValue).  The gate thus holds also for a body that the door
// gives to code that call_lent never sees.  CALLEE is the type of the body as
// the door calls it, with its value category: Body& for a call of the name,
// and Body&& for a forwarded call.  The tests are builtins of GCC, so they
// need no header:
//   LentCall<Callee, Arguments...>       the door can call the body
//   LentNothrowCall<Callee, Arguments...>
//                                        the call does not throw
//   LentCallTo<Result, Callee, Arguments...>
//                                        the result converts to Result
//   LentNothrowCallTo<Result, Callee, Arguments...>
//                                        the call and the conversion do not
//                                        throw
//   lent_result_t<Callee, Arguments...>  the type of the result
// A door calls its body with the call syntax, so a pointer to a member is no
// body.  A void Result takes each result, as INVOKE<void> does.  Otherwise a
// prvalue of the result converts to Result, and a conversion that binds a
// reference to a temporary is refused, as std::is_invocable_r is.  A door
// that owns its body and calls it one time, such as call_once, holds no lent
// body.  Its constraint states the call as a requires-expression.
template <class Callee, class... Arguments>
concept LentCall =
    HoldsNoLinearValue<Callee> && !__is_member_pointer(__remove_cvref(Callee)) && __is_invocable(Callee, Arguments...);

template <class Callee, class... Arguments>
concept LentNothrowCall = HoldsNoLinearValue<Callee> && !__is_member_pointer(__remove_cvref(Callee))
                       && __is_nothrow_invocable(Callee, Arguments...);

template <class Callee, class... Arguments>
    requires LentCall<Callee, Arguments...>
using lent_result_t = decltype(std::declval<Callee>()(std::declval<Arguments>()...));

namespace detail {

// True when a prvalue of the type From converts to Result: a void Result
// takes each value, and a conversion that binds a reference to a temporary
// is refused.  The two parameters of the test give a prvalue of From and a
// function that takes Result by value, so the call converts the prvalue
// with no move, as the copy elision of a result does.  Each is noexcept, so
// the test of the nothrow form reads the conversion alone.  The test reads
// no template that a unit could specialize.
template <class Result, class From>
concept ConvertsToResult = std::is_void_v<Result> || (requires(From (*make)() noexcept, void (*take)(Result) noexcept) {
                               take(make());
                           } && !__reference_converts_from_temporary(Result, From));

// The same with a conversion that does not throw.
template <class Result, class From>
concept ConvertsToResultNothrow =
    std::is_void_v<Result> || (requires(From (*make)() noexcept, void (*take)(Result) noexcept) {
        { take(make()) } noexcept;
    } && !__reference_converts_from_temporary(Result, From));

}  // namespace detail

template <class Result, class Callee, class... Arguments>
concept LentCallTo =
    LentCall<Callee, Arguments...> && detail::ConvertsToResult<Result, lent_result_t<Callee, Arguments...>>;

template <class Result, class Callee, class... Arguments>
concept LentNothrowCallTo = LentNothrowCall<Callee, Arguments...>
                         && detail::ConvertsToResultNothrow<Result, lent_result_t<Callee, Arguments...>>;

// True when the class owes a consume at its end (owes_consume).
[[nodiscard]] consteval bool owes_consume_at_end(std::meta::info type) {
    const std::meta::info bare = ::foundation::reflect::bare_type(type);
    return std::meta::is_class_type(bare) && ::foundation::reflect::carries_annotation(bare, ^^owes_consume);
}

// True when the class marks its own end: it carries the annotation linear, it
// is no sum, it owes no consume at its end, and no type argument of its
// template is linear.  A class that is linear only by the values that it
// holds, such as a class with a linear member, a closure with a linear
// capture, an Option or a Record of a token, marks no end of its own.  Its end
// drops each linear value that it holds, and no rule reads the end of such a
// value in the body of a door.  Complexity: linear in the template arguments
// of the class.
[[nodiscard]] consteval bool marks_own_end(std::meta::info type) {
    const std::meta::info bare = ::foundation::reflect::bare_type(type);
    if (!is_marked_linear(bare) || ::foundation::reflect::carries_annotation(bare, ^^sum)
        || ::foundation::reflect::carries_annotation(bare, ^^owes_consume)) {
        return false;
    }
    for (const ::foundation::reflect::TypeNode& argument :
         ::foundation::reflect::argument_components_of(::foundation::reflect::TypeNode{bare, false})) {
        const bool is_held_type =
            !argument.is_value_argument
            && (!std::meta::is_class_type(argument.type) || std::meta::is_complete_type(argument.type));
        if (is_held_type && is_linear_type(argument.type)) return false;
    }
    return true;
}

[[nodiscard]] consteval bool parts_state_own_end(std::meta::info type);

// True when the class states its own end: it marks its own end, and each
// linear value that it holds by value states its own end too
// (parts_state_own_end).  A door that ends such a class ends each value that
// it holds with no run-time check.  Complexity: linear in the bases, the
// members and the template arguments that the class reaches by value.
[[nodiscard]] consteval bool states_own_end(std::meta::info type) {
    return marks_own_end(type) && parts_state_own_end(type);
}

// True when each linear value that the class holds by value states its own
// end: a base, a data member, a capture, or the element of an array that it
// holds.  The end of the class ends each such value in its own frame.  A sum
// of a linear payload, such as a data member Option<Token>, states no end of
// its own, because its end with a payload drops a value that a consumer must
// take, and the end of a class that holds one is no consume.  So such a class
// goes to its consumers, and no door ends it.  Complexity: linear in the bases
// and the members that the class reaches by value.
[[nodiscard]] consteval bool parts_state_own_end(std::meta::info type) {
    const std::meta::info bare = ::foundation::reflect::bare_type(type);
    for (const ::foundation::reflect::TypeNode& part :
         ::foundation::reflect::member_components_of(::foundation::reflect::TypeNode{bare, true})) {
        if (!part.is_held_by_value) continue;
        const std::meta::info held = std::meta::remove_all_extents(part.type);
        if (is_linear_type(held) && !states_own_end(held)) return false;
    }
    return true;
}

// A linear value whose class states its own end, so the drop door can end
// it.  Each other linear value goes to the consumer of each value that it
// holds.
template <class T>
concept DroppableLinear = LinearValue<T> && states_own_end(^^T);

// The drop door that reports nothing.  It moves the value into its own
// frame, so the destructor of the value runs before the door returns.  A
// search for this annotation lists each deliberate discard.  A class whose
// destructor checks that its value was consumed, such as a tracked
// fixy::Linear<T>, ends through its own drop door, because this door
// destroys a live value.
template <DroppableLinear T>
[[= drop_door{}]] constexpr void drop(T&& value) noexcept {
    T dropped(static_cast<T&&>(value));
    static_cast<void>(dropped);
}

// A class that holds a linear value and marks no end of its own would end
// that value in the frame of the door, where no rule reads the end.  The
// deleted twin gives the reason.
template <LinearValue T>
    requires(!marks_own_end(^^T) && !owes_consume_at_end(^^T))
constexpr void drop(T&&) = delete("the drop door ends only a class that states its own end.  This class is linear "
                                  "by the values that it holds: give each value to its consumer, or end each one at "
                                  "its own door");

// A class that owes a consume at its end, such as a live fixy::Linear<T>,
// would end with its obligation open in the frame of the door.  The deleted
// twin gives the reason.
template <LinearValue T>
    requires(owes_consume_at_end(^^T))
constexpr void drop(T&&) = delete("the drop door ends no class that owes a consume at its end, such as a live "
                                  "fixy::Linear: give the value to its consumer, or end it at its own drop door");

// A class that marks its own end and holds a linear value that states no end
// of its own, such as a data member Option<Token>, would end that value in
// the frame of the door with no consume.  The deleted twin gives the reason.
template <LinearValue T>
    requires(marks_own_end(^^T) && !parts_state_own_end(^^T))
constexpr void drop(T&&) = delete("the drop door ends a class only when each linear value that it holds states its "
                                  "own end.  This class holds a value that states no end of its own, such as an "
                                  "Option of a linear payload: take that value out and give it to its consumer, or "
                                  "give the class a consumer that does");

// A named value stays with the caller, so a drop of it would leave a
// second name for the value.  The deleted twin gives the reason.
template <class T>
    requires(is_linear_type(^^T))
constexpr void drop(T&) = delete("the drop door ends a linear value that the caller gives up.  Pass it with std::move");

// The exchange door, the form of mem::replace of Rust.  A function that takes
// a linear value by a reference that is not const borrows it, so a move out
// of the reference would leave the caller a spent value, which looks the same
// as a live one.  The rule must-consume refuses such a move (the kind
// borrow-move-out).  This door gives the old value back and leaves the
// replacement in the slot, so the caller keeps a live value.  The two moves
// do not throw, as the shape of a linear class needs.
template <LinearValue T>
    requires(std::is_nothrow_move_assignable_v<T>)
[[nodiscard]] constexpr T exchange(T& slot, T replacement) noexcept {
    T old(static_cast<T&&>(slot));
    slot = static_cast<T&&>(replacement);
    return old;
}

// A closure that the once door can call: a class, not a reference and not
// const, that runs as an rvalue with the arguments.  The door owns the
// closure, so the closure can hold a linear value, and the test is the call
// itself, not a lent call test.
template <class Closure, class... Arguments>
concept OnceClosure = std::is_class_v<Closure> && !std::is_reference_v<Closure> && !std::is_const_v<Closure>
                   && requires(Closure&& closure, Arguments&&... arguments) {
                          static_cast<Closure&&>(closure)(static_cast<Arguments&&>(arguments)...);
                      };

// True when the call of the once door does not throw.  The test states the
// call as a compound requirement, as OnceClosure does.  A noexcept operator
// on the call would warn for a closure that throws nothing and states no
// noexcept (-Wnoexcept).
template <class Closure, class... Arguments>
concept OnceNothrowClosure = requires(Closure&& closure, Arguments&&... arguments) {
    { static_cast<Closure&&>(closure)(static_cast<Arguments&&>(arguments)...) } noexcept;
};

// The once door.  The closure moves into the frame of the door, and the door
// calls it one time with the forwarded arguments, such as a context and a
// key by reference, so no second call of the same closure can follow.  A
// closure whose call operator moves a linear capture out goes through this
// door: each other call of it can run the body again and give a second value
// of one capture (the rule must-consume).  The result is a value, so it holds
// no reference into the closure, whose end follows the call.
template <class Closure, class... Arguments>
    requires OnceClosure<Closure, Arguments...>
[[= once_door{}]] constexpr auto
    call_once(Closure&& closure, Arguments&&... arguments) noexcept(OnceNothrowClosure<Closure, Arguments...>) {
    Closure owned(static_cast<Closure&&>(closure));
    return static_cast<Closure&&>(owned)(static_cast<Arguments&&>(arguments)...);
}

// A named closure stays with the caller, so a call of it here would leave a
// second name that can call it again.  The deleted twin gives the reason.
template <class Closure, class... Arguments>
    requires(std::is_class_v<Closure>)
constexpr void call_once(Closure&, Arguments&&...) = delete("the once door takes the closure that the caller gives "
                                                            "up.  Pass it with std::move");

// The type that the call of the once door gives, a reference included: the
// result of the closure that call_once calls.  call_once gives it as a value.
// The closure can hold a linear value, as for the door, so the type comes
// from the call and not from lent_result_t.
template <class Closure, class... Arguments>
    requires OnceClosure<Closure, Arguments...>
using once_result_t = decltype(std::declval<Closure>()(std::declval<Arguments>()...));

// True when an object of the type OWNER holds an object of the type PART in
// its own storage: OWNER itself, or a base or a member by value of OWNER or
// of such a part, also an element of an array.  A member by reference names
// an object outside the storage, so its referent does not count, and a
// pointer is a value of its own.  Complexity: linear in the bases and the
// members by value of the classes in the storage of OWNER.
[[nodiscard]] consteval bool holds_in_storage(std::meta::info owner, std::meta::info part) {
    const std::meta::info bare = std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(owner)));
    if (bare == part) return true;
    if (!std::meta::is_class_type(bare) && !std::meta::is_union_type(bare)) return false;
    if (!std::meta::is_complete_type(bare)) return false;
    for (const ::foundation::reflect::TypeNode& component :
         ::foundation::reflect::member_components_of(::foundation::reflect::TypeNode{bare, true})) {
        if (!component.was_reference && holds_in_storage(component.type, part)) return true;
    }
    return false;
}

// True when the body BODY can take its argument at POSITION by a reference:
// the parameter at POSITION of a function, a pointer to a function, or the
// one call operator of a class is a reference.  A call operator that is a
// template, or a class with more than one, gives true, so the test fails
// closed.  Complexity: linear in the members of the class of the body.
[[nodiscard]] consteval bool takes_reference_at(std::meta::info body, std::size_t position) {
    std::meta::info bare = std::meta::dealias(std::meta::remove_cvref(body));
    if (std::meta::is_pointer_type(bare)) bare = std::meta::remove_pointer(bare);
    if (std::meta::is_function_type(bare)) {
        const ::foundation::reflect::ReflectionList parameters =
            ::foundation::reflect::reflection_list(std::meta::parameters_of(bare));
        return position >= parameters.size() || std::meta::is_reference_type(parameters[position]);
    }
    if (!std::meta::is_class_type(bare) || !std::meta::is_complete_type(bare)) return true;
    std::meta::info call{};
    std::size_t calls = 0;
    bool has_call_template = false;
    static_cast<void>(::foundation::reflect::find_member(
        bare, std::meta::access_context::unprivileged(), [&call, &calls, &has_call_template](std::meta::info member) {
            if (std::meta::is_operator_function_template(member)
                && std::meta::operator_of(member) == std::meta::operators::op_parentheses) {
                has_call_template = true;
            } else if (std::meta::is_operator_function(member)
                       && std::meta::operator_of(member) == std::meta::operators::op_parentheses) {
                call = member;
                ++calls;
            }
            return false;
        }));
    if (has_call_template || calls != 1) return true;
    const ::foundation::reflect::ReflectionList parameters =
        ::foundation::reflect::reflection_list(std::meta::parameters_of(call));
    return position >= parameters.size() || std::meta::is_reference_type(std::meta::type_of(parameters[position]));
}

// True when the argument at POSITION, of the reflected type ARGUMENT, is an
// rvalue whose storage can hold the object that the reference RESULT names:
// an argument of a class or a union that holds an object of the type of the
// result, or a scalar of that type that the body takes by a reference.  A
// scalar that the body takes by value, such as an index, is a copy, so the
// result cannot name it.
[[nodiscard]] consteval bool is_rvalue_storage_of(std::meta::info body, std::size_t position, std::meta::info argument,
                                                  std::meta::info result) {
    if (std::meta::is_lvalue_reference_type(argument)) return false;
    const std::meta::info bare = std::meta::dealias(std::meta::remove_cvref(argument));
    if (!holds_in_storage(bare, result)) return false;
    return std::meta::is_class_type(bare) || std::meta::is_union_type(bare) || takes_reference_at(body, position);
}

// The test of ReturnsIntoRvalueArgument for a body whose result is a
// reference.
template <class Body, class... Arguments>
[[nodiscard]] consteval bool returns_into_rvalue_argument() {
    if constexpr (sizeof...(Arguments) == 0) {
        return false;
    } else {
        const std::meta::info result = std::meta::dealias(^^std::remove_cvref_t<lent_result_t<Body&&, Arguments&&...>>);
        std::size_t position = 0;
        bool is_found = false;
        ((is_found = is_found || is_rvalue_storage_of(^^Body, position, ^^Arguments, result), ++position), ...);
        return is_found;
    }
}

// True when a call of BODY with ARGUMENTS gives a reference into the storage
// of an argument that the caller passes as an rvalue: a temporary, which ends
// with the full expression of the call, or a moved object.  The result names
// an object of its type in that storage (is_rvalue_storage_of), so the
// reference can outlive its object.  The test reads the types only: a body
// whose reference names another object of the same type passes its argument
// as an lvalue.  A call with lvalue arguments only, the most common one,
// stops at the first test of the pack, with no walk.
template <class Body, class... Arguments>
concept ReturnsIntoRvalueArgument =
    (!std::is_lvalue_reference_v<Arguments> || ...)
    && std::is_reference_v<lent_result_t<Body&&, Arguments&&...>> && returns_into_rvalue_argument<Body, Arguments...>();

// The reason of the deleted twin of the lent door for such a call.
#define CRUCIBLE_LENT_RVALUE_REFERENCE_REFUSAL                                                                    \
    "the body returns a reference into the storage of an argument that the caller passes as an rvalue, and that " \
    "argument can end before the reference: name the argument, pass it as an lvalue, and keep it while the "      \
    "reference lives"

// The lent door.  A door of the base calls a body that its caller lends
// through this function, with the forwarded arguments, and it can call the
// body more than one time or not at all.  A call is no consume, so the
// constraint refuses a body that holds a linear value by value, and a door
// that calls its body only here needs no gate of its own.  The body keeps its
// value category: a door that passes the name of its body calls it as an
// lvalue, as a call of the name does.  A reference result that can name the
// storage of an rvalue argument has a deleted twin
// (ReturnsIntoRvalueArgument).  The door always inlines, so it costs no
// instruction, also in a build with no optimization.
template <class Body, class... Arguments>
    requires LentCall<Body&&, Arguments&&...> && (!ReturnsIntoRvalueArgument<Body, Arguments...>)
[[= lent_door{}]] CRUCIBLE_INLINE constexpr decltype(auto)
    call_lent(Body&& body, Arguments&&... arguments) noexcept(LentNothrowCall<Body&&, Arguments&&...>) {
    return static_cast<Body&&>(body)(static_cast<Arguments&&>(arguments)...);
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason.  The overload tests no call, so a linear body
// that no call fits gets this reason too.
template <class Body, class... Arguments>
    requires(!HoldsNoLinearValue<Body>)
constexpr void call_lent(Body&& body, Arguments&&... arguments) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A call whose reference result names the storage of an rvalue argument
// binds to this overload (ReturnsIntoRvalueArgument), so the refusal gives
// its reason.
template <class Body, class... Arguments>
    requires LentCall<Body&&, Arguments&&...> && ReturnsIntoRvalueArgument<Body, Arguments...>
constexpr void call_lent(Body&& body, Arguments&&... arguments) = delete(CRUCIBLE_LENT_RVALUE_REFERENCE_REFUSAL);

// A body that a door can call with ARGUMENTS and then with the value that MAKE gives,
// and whose result is no reference, so it names no storage of them.
template <class Body, class Make, class... Arguments>
concept LentCallOfMade = HoldsNoLinearValue<Body> && HoldsNoLinearValue<Make>
                      && requires(Body&& body, Make const& make, Arguments&&... arguments) {
                             requires !__is_reference(
                                 decltype(static_cast<Body&&>(body)(static_cast<Arguments&&>(arguments)..., make())));
                         };

// The lent door for a body that takes a value with no copy and no move, such as the
// source of the build of a Paired.  call_lent gives its arguments on by reference, so
// it cannot build such a parameter.  Here the result of make builds the parameter of
// the body in place, after the arguments.  make is a closure of the door, and not of
// its caller.
template <class Body, class Make, class... Arguments>
    requires LentCallOfMade<Body&&, Make, Arguments&&...>
[[= lent_door{}]] CRUCIBLE_INLINE constexpr auto
    call_lent_with_made(Body&& body, Make const& make, Arguments&&... arguments) noexcept(
        noexcept(static_cast<Body&&>(body)(static_cast<Arguments&&>(arguments)..., make()))) {
    return static_cast<Body&&>(body)(static_cast<Arguments&&>(arguments)..., make());
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason.
template <class Body, class Make, class... Arguments>
    requires(!HoldsNoLinearValue<Body>)
constexpr void call_lent_with_made(Body&& body, Make const& make,
                                   Arguments&&... arguments) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// The lent check of a door that keeps a body of its caller and calls it
// later, such as the stage of a walk, a frame slot or a handle that a deeper
// door calls.  The door states the check at the start of its body, and the
// constraint refuses a body that holds a linear value, as the constraint of
// call_lent does.  The check reads no byte of the body, and it always inlines,
// so it costs no instruction.
template <class Body>
    requires HoldsNoLinearValue<Body>
[[= lent_door{}]] CRUCIBLE_INLINE constexpr void lend_kept(Body const& /*body*/) noexcept {}

// A kept body that holds a linear value binds to this overload, so the
// refusal gives its reason.
template <class Body>
    requires(!HoldsNoLinearValue<Body>)
constexpr void lend_kept(Body const& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// Why a caller ends a body that no door called (end_unrun_body).
enum class UnrunReason : std::uint8_t {
    // A door could not start the thread of the body, and the caller gives
    // the body up.
    start_refused,
    // A test of a refused start ends the body that came back.
    refusal_test,
    // A frame door could not lend the end that the body takes, such as the
    // producer end of a merge channel while its root is out of the pool, and
    // the caller gives up the body that came back, or a door ends a body that
    // holds no linear value.
    lend_refused,
};

// A body that no door called and that holds a linear value by value: a
// class, such as a closure with a linear capture, that marks no end of its
// own (marks_own_end), and each linear value that it holds states its own end
// (parts_state_own_end).  So the end of the body ends each such value with no
// run-time check.
template <class Body>
concept UnrunBody = LinearValue<Body> && std::is_class_v<Body> && !marks_own_end(^^Body) && !owes_consume_at_end(^^Body)
                 && parts_state_own_end(^^Body);

// The one door that ends a body that no door called and that holds a linear
// value by value, such as a body that a refused start of a thread gives back.
// The body moves into the frame of the door, so each linear value that it
// holds ends there with no consume.  The reason tells why the caller gives
// the body up.  A search for this door lists each such end.
template <UnrunBody Body>
[[= detach_door{}]] constexpr void end_unrun_body(Body&& body, UnrunReason /*reason*/) noexcept {
    Body ended(static_cast<Body&&>(body));
    static_cast<void>(ended);
}

// A named body stays with the caller, so an end of it here would leave a
// second name for its values.  The deleted twin gives the reason.
template <class Body>
    requires(is_linear_type(^^Body))
constexpr void end_unrun_body(Body&, UnrunReason) = delete("the door ends a body that the caller gives up.  Pass it "
                                                           "with std::move");

// A body that holds a linear value that states no end of its own, such as a
// capture Option<Token> or a capture of a live fixy::Linear<T>, would end that
// value in the frame of the door with no consume.  The deleted twin gives the
// reason.
template <class Body>
    requires(LinearValue<Body> && std::is_class_v<Body> && !marks_own_end(^^Body) && !owes_consume_at_end(^^Body)
             && !parts_state_own_end(^^Body))
constexpr void end_unrun_body(Body&&, UnrunReason) = delete(
    "the door ends a body only when each linear value that the body holds states its own end.  This body holds a "
    "value that states no end of its own, such as an Option of a linear payload or a live fixy::Linear: give the "
    "body to call_once, and let it consume that value");

// A value that owes a consume at its end, such as a live fixy::Linear<T>, is
// no body that a door can end.  The deleted twin gives the reason.
template <class Body>
    requires(LinearValue<Body> && owes_consume_at_end(^^Body))
constexpr void end_unrun_body(Body&&, UnrunReason) =
    delete("the door ends no value that owes a consume at its end, such as a live fixy::Linear: give the value to its "
           "consumer");

}  // namespace foundation::linear
