#pragma once

// The key of a whole move: an owner can move together with the object that
// holds it, and no code can move it out of that object.
//
//   class Kept {
//   public:
//       Kept(Kept&& from, WholeMove const& =
//                             whole_move_at(std::meta::access_context::current())) noexcept;
//   };
//   struct Holder { Kept first; Kept second; };
//
//   Holder next{std::move(holder)};          // the two owners move along
//   Kept out{std::move(holder.first)};       // does not compile
//
// Owner that stays
//   Most owners in a class never leave it: they end when the class ends.  The
//   type can say so.  Such an owner has no assignment from its own class, and its
//   one move constructor takes the key as its second parameter, with the default
//   argument above, and does not throw.  C++ evaluates a default argument where the
//   call stands, so access_context::current() names the function that makes the move.
//   whole_move_at gives a key only to a move constructor.  The implicit move
//   constructor of a holder is one, and so is one that a holder writes itself.
//   Each other function, a lambda and a capture get no key, so the move does not
//   compile, and the error gives the reason.  The key is empty, so the move costs
//   what a free move costs.
//
//   A class that takes the key and breaks one of these rules is no such owner.  Each
//   gate of the base refuses it, and so does the move of each class that holds it.
//
// Question about such an owner
//   whole_move_at is not noexcept, and this is on purpose.  A trait does not
//   evaluate the default argument, so std::is_move_constructible_v is true for the
//   owner, although each use refuses.  But a call that is not noexcept makes the
//   expression one that can throw, so std::is_nothrow_move_constructible_v is false.
//   The doors of the base ask that trait, so each door that needs a free move
//   refuses the owner with no rule of its own.  The holder has the trait, because
//   its move constructor reads only the noexcept of the constructors of its members.
//   MovesWithHolder tells such an owner from an object that does not move at all.
//
// Wrapper of such an owner
//   A class template that wraps the owner, such as an Option or a std::pair, is no
//   holder: a free move of the wrapper would take the owner out of the object around
//   it.  So whole_move_at refuses the move constructor of a class that has such an
//   owner as a template argument.  A wrapper that can stand in a holder asks for the
//   key at its own move, and it is such an owner itself.  It gives its key on to the
//   move of its parts as an argument.  The places of the owner in the base are:
//     Option        holds it, and asks for the key.
//     Box, HeapArray, SegmentList
//                   hold it.  The block is then its holder: the owner ends with the
//                   block, and no element moves.  The container moves freely, and the
//                   owner goes along in the block.  A container that must stay in a
//                   class says so itself.
//     Keyed         holds an owner that a maker builds in place, and it never moves.
//     Result        refuses it.  A Result hands its value on, so the value must move.
//     OneOf         refuses it.  Its doors move a new alternative in, and none builds
//                   one in place.  Hold an Option for each alternative.
//     FixedList, and a list that grows
//                   refuse it.  Their own doors move an element to a different place.
//     FixedArray, Linear, Tagged and each other wrapper
//                   can stand where they do not move, and the key refuses their move.
//                   To ask for the key, a FixedArray would ask its element about the
//                   move.  That question comes too early for an element that is a nested
//                   class of the class around the array, and its wrong answer stays.
//                   Hold a HeapArray, or an Option for each owner.
//
// Move assignment of a holder
//   An assignment operator takes no second parameter, so a holder of such an owner
//   has no move assignment.  A door that ends the old holder and builds the next
//   one in its place needs no key, because it calls the move constructor of the
//   holder.  The assignment of an Option of the holder is that door: its flag tells
//   that no holder is there between the two steps.  An assignment of the holder
//   itself would need such a flag in each holder, because the end of an owner can
//   run code that reads the holder.  So the type gives no assignment, and nothing
//   is paid at run time.
//
// Limits: ways out that the key does not see
//   A move constructor that a class writes can take from an object of a different
//   class, and the key accepts it: the key knows the function and not the source of
//   the move.  So a hand-written move constructor is a place for the eye of a reader.
//   A move constructor can also keep its access context, and whole_move_at takes a
//   context that code kept.  Code that does this names whole_move_at itself.
//   A class that is no template, and that has the owner as its one member, is a holder:
//   the owner ends with that class, and the class itself can move.
//   A template that gets the owner in another way than as a type argument, such as a
//   const type, a reflection or a local class of a function template, is a holder too.
//   A class that takes the key and has an assignment from its own class leaves a holder
//   by that assignment, also as the element of a FixedArray, as long as no holder of it
//   moves.
//
// Limits: correct holders that the key refuses
//   A template with a staying owner as its argument and with a different one as its
//   member, such as a store of such elements in a staying block.
//   A base that names its derived class, when that class takes the key.
//   A constructor that a move constructor delegates to, because it is no move
//   constructor.  Give it the key as an argument.
//   A member with [[no_unique_address]] and an initializer that is a call.  The language
//   gives no elision there, so the member moves.  Build the member with a constructor.

#include <foundation/reflect/Refusal.h>

#include <cstddef>
#include <meta>
#include <type_traits>

namespace foundation::core {

class WholeMove;

// The key for a call at AT, or a compile error when AT is no move constructor.  The
// function is not noexcept on purpose (the question about such an owner).
consteval WholeMove whole_move_at(std::meta::access_context at);

// The key.  Only whole_move_at builds one, and no code copies it, so a move
// constructor can only give its own key on to the parts that it moves.  The two
// constructors are user-provided and private, so std::bit_cast and a lifetime start
// over bytes build no key, as for niche_key of foundation/core/Choice.h.
class WholeMove final {
    friend consteval WholeMove whole_move_at(std::meta::access_context at);

    consteval WholeMove() noexcept {}
    consteval WholeMove(WholeMove const&) noexcept {}

public:
    WholeMove& operator=(WholeMove const&) = delete("a key of a whole move belongs to one move constructor");
};

namespace detail {

// An empty type that is not the key.
struct NoWholeMove final {};

}  // namespace detail

// A class whose move takes the key.  A constructor that takes each second argument, such
// as one with a pack, takes no key: it builds an object and moves none.  The first test
// is the one that each payload of the base answers already, so a type with a free move
// pays for nothing more.  An aggregate declares no constructor, and an object that does
// not move takes no key.  These two tests come before the ones with two arguments, because
// two arguments in parentheses would fill the members of an aggregate, and the initializer
// of a further member can be an error that no trait catches.
template <class T>
concept TakesWholeMove = std::is_object_v<T> && !std::is_nothrow_move_constructible_v<T> && !std::is_aggregate_v<T>
                      && std::is_move_constructible_v<T> && std::is_constructible_v<T, T&&, WholeMove const&>
                      && !std::is_constructible_v<T, T&&, detail::NoWholeMove const&>;

// An owner that moves only together with its holder: a class that takes the key and
// keeps the rules of such an owner.
template <class T>
concept MovesWithHolder = TakesWholeMove<T> && std::is_nothrow_constructible_v<T, T&&, WholeMove const&>
                       && !std::is_assignable_v<T&, T&&> && std::is_nothrow_destructible_v<T>;

namespace detail {

// True for a move constructor with the key of a whole move as its second parameter.
[[nodiscard]] consteval bool takes_whole_move(std::meta::info function) {
    if (!std::meta::is_move_constructor(function)) return false;
    auto const parameters = std::meta::parameters_of(function);
    return parameters.size() == 2 && std::meta::type_of(parameters[1]) == ^^WholeMove const&;
}

// The answer of a class to the question of the key: it takes none, it takes the key and
// breaks a rule of an owner that stays, or it is such an owner.
enum class KeyAnswer : unsigned char {
    none,
    broken,
    staying
};

template <class T>
inline constexpr KeyAnswer key_answer_v = !TakesWholeMove<T> ? KeyAnswer::none
                                        : MovesWithHolder<T> ? KeyAnswer::staying
                                                             : KeyAnswer::broken;

// The answer of a type, or of the element of an array type.  A type that is no complete
// class takes no key.
[[nodiscard]] consteval KeyAnswer key_answer_of(std::meta::info type) {
    std::meta::info const element = std::meta::dealias(std::meta::remove_all_extents(type));
    if (!std::meta::is_class_type(element) || !std::meta::is_complete_type(element)) return KeyAnswer::none;
    return std::meta::extract<KeyAnswer>(std::meta::substitute(^^key_answer_v, {element}));
}

// True when the class, or a class around it, is an instance of a class template for a
// class that takes the key, or for an array of such a class.  Such a class wraps the
// owner.  Complexity: O(template arguments of the classes).
[[nodiscard]] consteval bool wraps_staying_owner(std::meta::info type) {
    while (std::meta::is_type(type)) {
        if (std::meta::has_template_arguments(type)) {
            auto const arguments = std::meta::template_arguments_of(type);
            for (std::size_t index = 0; index < arguments.size(); ++index) {
                if (std::meta::is_type(arguments[index]) && key_answer_of(arguments[index]) != KeyAnswer::none) {
                    return true;
                }
            }
        }
        type = std::meta::parent_of(type);
    }
    return false;
}

// Refuses a holder with a member or a base that takes the key and breaks a rule of an
// owner that stays.  AT is the context of the move constructor of the holder, so it sees
// each private part.  Complexity: O(members + bases).
consteval void refuse_broken_parts(std::meta::info holder, std::meta::access_context at) {
    auto const refuse = [](std::meta::info part) {
        if (key_answer_of(part) != KeyAnswer::broken) return;
        ::foundation::reflect::refuse_at_compile_time(
            "this class takes the key of a whole move, but it is no owner that ends with its holder: its move with the "
            "key and its end must be noexcept, and it must have no assignment from its own class",
            part);
    };
    auto const members = std::meta::nonstatic_data_members_of(holder, at);
    for (std::size_t index = 0; index < members.size(); ++index)
        refuse(std::meta::type_of(members[index]));
    auto const bases = std::meta::bases_of(holder, at);
    for (std::size_t index = 0; index < bases.size(); ++index)
        refuse(std::meta::type_of(bases[index]));
}

}  // namespace detail

consteval WholeMove whole_move_at(std::meta::access_context at) {
    std::meta::info const scope = at.scope();
    if (!std::meta::is_function(scope) || !std::meta::is_move_constructor(scope)) {
        ::foundation::reflect::refuse_at_compile_time(
            "this owner ends with its holder, so it moves only as a part of its holder: move the holder, or hold an "
            "owner that moves",
            scope);
    }
    std::meta::info const holder = std::meta::parent_of(scope);
    detail::refuse_broken_parts(holder, at);
    if (!detail::takes_whole_move(scope) && detail::wraps_staying_owner(holder)) {
        ::foundation::reflect::refuse_at_compile_time(
            "this class template wraps an owner that ends with its holder, so a free move of the wrapper would take the "
            "owner out: give the move constructor of the wrapper the key of a whole move, or hold the owner with no "
            "wrapper",
            holder);
    }
    return WholeMove{};
}

}  // namespace foundation::core
