#pragma once

// The marks of the transfer of a value between threads, the statements about a class that
// is only declared, and the readers of both.
//
//   sendable, synchronized, by_arguments ...   the annotations of a class
//   opaque_facts, opaque_seal                  one statement of a registry, and its seal
//   Property                                   the properties that the walks ask
//   detail::StatedMarks                        the annotations of one complete class
//   detail::owned_arguments_of                 the type arguments that a class owns
//   detail::statement_of                       the statement of a class in its registry
//   detail::is_closed_class                    true when no foreign code builds the class
//   detail::check_refers_static_statement      the check of a statement of refers_static{}
//
// This header reads what one class states, and it asks no property of a type.  The walks
// that ask the properties are in foundation/Transfer.h, which includes this header.  The
// parts of a class (foundation/core/TypeParts.h) and the walk engine
// (foundation/core/TypeWalk.h) read the marks here, so they stand below those walks.
//
// The rules and the meaning of each mark are in the header text of foundation/Transfer.h.
// A name in parentheses below, such as (the annotations), (the opaque types) or (rule 6),
// is a section or a rule of that text, or a function of that header.

#include <foundation/BorrowStatement.h>
#include <foundation/Linear.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>

namespace foundation::transfer {

// The annotations (the annotations).
struct sendable final {};
struct not_sendable final {};
struct shareable final {};
struct not_shareable final {};
// An owner of the objects of its type arguments.  An empty list of positions
// names each type argument.  The class deduces the empty list from {}.
template <std::size_t... Positions>
    requires((Positions < 64) && ...)
struct by_arguments final {};
// The three statements of a borrow, refers, refers_unique and refers_deep,
// and their reader borrow_target_of are in foundation/BorrowStatement.h.
// A borrow class whose doors name one object, as a Ref does, and no run of
// objects, as a View does.  The quarantine plugin reads the mark on a class of the
// base: a move through such a door is a move of that object.  The walk reads it for
// the object of the process.
struct names_one_object final {};
struct refers_static final {};
struct thread_bound final {};
// A class that no object of static storage holds, because a body that captures nothing
// reaches such an object.  Each source of a context states it (foundation/effects/Ctx.h).
// Only the quarantine plugin reads the mark, as it reads thread_bound{} for this rule (the
// thread-bound statics).  The mark says nothing about one owner thread: each thread can hold
// a source of its own.  So a class with this mark alone is no token of a door, and a cell of
// one proven value takes no proof of it (the proof of a door of foundation/Transfer.h).
struct no_static_storage final {};
struct payload_cell final {};
// A plain cell that the protocol of its holder hands from one thread to
// another, as a cell of a ring is.  Its steps are plain, so the class states no
// shared write, and each door of its holder takes a proof.  The check of the
// plain state of a synchronized class reads the first type argument as a value
// that moves between threads: it must be Sendable, and the walk reads no part
// of it.
struct handoff_cell final {};
struct synchronized final {};
// A cell that states synchronized{}, whose one member is its value, and whose constructor
// checks that statement for each instance (is_synchronized).  So each door of a cell that
// a program builds takes a proof of the one owner thread, as in ProofCell of
// fixy/handle/ProofCell.h.  The member check of a class reads such a cell as its value
// (holds_one_proven_value_ of foundation/core/TypeParts.h).  It trusts the mark only on a
// class of the base, and it runs no walk of its own.
struct proven_cell final {};
// A class that two threads can write, but whose state shows no body what a sibling did.
// Its doors keep two facts.  A door that shows what another thread did takes the tag of
// Nondet.  A door that waits runs the work that it waits for, so its wait ends when that
// work ends.  That work ends, because the bodies that such a door runs cannot wait for
// each other: a PoolHost takes each half and each grain through rule 13 of
// foundation/Closure.h.
// first_shared_cell and first_writable_cell pass such a class for a body with no tag of
// Nondet.
// Only a class of the base states the mark, and a class outside it stops the build.
struct lends_no_wait final {};
// A class with a door that can park the calling thread, and that can run a job of another
// caller on it while it waits, such as a worker of a pool.  A door that holds a lock while
// its body runs refuses a body that reaches such a class (ReachesNoParkingDoor): the other
// holders would spin for the time of the wait, and the job can take the same lock on the
// same thread.  A kernel refuses it too, because a kernel waits for nobody.
struct parks_its_caller final {};
struct shares final {};
// An owner of a resource of the kernel by its number, and a borrow of such a
// resource by its number.  The quarantine plugin reads the two marks, and the
// check of a borrow statement of foundation/core/TypeParts.h reads
// refers_by_number (the numbers).
struct owns_by_number final {};
struct refers_by_number final {};
// A function whose result names a part of an object that it reads: a part of
// its own object, or of its argument at Position, as the get of a Record gives
// an element of the Record that it takes.  An empty list names the object of a
// member function, and one position names an argument of a function with no
// object, from 0.  Only the quarantine plugin reads the mark, and only on a
// function of the base: the rule escape-doors reads a call of such a function
// on a part as that part.
template <std::size_t... Position>
    requires(sizeof...(Position) <= 1 && ((Position < 64) && ...))
struct gives_part final {};
// A member function template whose result names the part of its own object at
// the constant index of its first template argument, as the at of a Record
// gives an element of the Record.  The parts at two indices have storage of
// their own: a product type, never the alternatives of a sum.  Only the
// quarantine plugin reads the mark, and only on a function of the base: the
// borrow checks read a call as a loan of that one part, so a change of a
// different part ends no borrow of it.  The rule escape-doors reads the mark
// as gives_part with no position.  A mark on a member of a class with the mark
// sum of foundation/Linear.h, or with a first template argument that is no
// constant index, states no part.
struct gives_indexed_part final {};

// A statement of the facts of a class that is only declared, and the seal of
// a registry of such statements (the opaque types).  is_synchronized states
// that two threads can write an object of the class at the same time.  Both
// are structural types, so the walk reads a variable of each as a constant.
struct opaque_facts {
    std::meta::info type{};
    bool is_sendable = false;
    bool is_shareable = false;
    bool is_synchronized = false;
};

struct opaque_seal {
    std::size_t count = 0;
};

// The properties that first_refusal walks (the three properties, the value
// beside its sender and the value that outlives its sender).  The shared
// write has a walk of its own, is_synchronized.
enum class Property : unsigned char {
    Send = 0,
    Share = 1,
    SendBeside = 2,
    SendOwned = 3,
};

namespace detail {

[[nodiscard]] consteval bool states(std::meta::info type, std::meta::info annotation) {
    return ::foundation::reflect::carries_annotation(type, annotation);
}

// Each function below has no constant definition.  A call to one stops the
// constant evaluation, and the diagnostic names the fault of a statement of
// by_arguments.
void a_class_has_two_statements_of_by_arguments() noexcept;
void an_owned_position_names_no_type_argument() noexcept;

// The type arguments that a class owns, from its statement of by_arguments:
// each type argument, or the named positions, one bit for each position.
class OwnedArguments {
public:
    consteval OwnedArguments() noexcept = default;
    consteval OwnedArguments(bool is_each, unsigned long long positions) noexcept
        : is_stated_{true}, is_each_{is_each}, positions_{positions} {}

    // True when the class states by_arguments.
    [[nodiscard]] consteval bool is_stated() const noexcept { return is_stated_; }

    // True when the class owns the argument at the position, which names a
    // type argument.
    [[nodiscard]] consteval bool owns(std::size_t position) const noexcept {
        return is_stated_ && (is_each_ || (position < 64 && ((positions_ >> position) & 1ULL) != 0));
    }

private:
    bool is_stated_ = false;
    bool is_each_ = false;
    unsigned long long positions_ = 0;
};

// True when the annotation is a statement of by_arguments.
[[nodiscard]] consteval bool is_by_arguments(std::meta::info annotation) {
    const std::meta::info mark = std::meta::dealias(std::meta::remove_cv(std::meta::type_of(annotation)));
    return std::meta::has_template_arguments(mark) && std::meta::template_of(mark) == ^^by_arguments;
}

// The arguments that the class owns.  A named position that is no type
// argument of the class, and two statements on one class, stop the build.
// Complexity: linear in the annotations and the template arguments of the
// class.
[[nodiscard]] consteval OwnedArguments owned_arguments_of(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    const refl::TemplateAnnotations statements = refl::template_annotations_of(type, ^^by_arguments);
    if (statements.count == 0) return OwnedArguments{};
    if (statements.count > 1) a_class_has_two_statements_of_by_arguments();
    const unsigned long long named = refl::argument_bits_of(statements.first_type);
    if (named == 0) return OwnedArguments{true, 0};
    unsigned long long types = 0;
    if (std::meta::has_template_arguments(type)) {
        std::size_t position = 0;
        for (const refl::TypeNode& argument : refl::argument_components_of(refl::TypeNode{type, true})) {
            if (position < 64 && !argument.is_value_argument) types |= 1ULL << position;
            ++position;
        }
    }
    if ((named & ~types) != 0) an_owned_position_names_no_type_argument();
    return OwnedArguments{false, named};
}

// True when the type states by_arguments, with each form of the positions.
[[nodiscard]] consteval bool states_by_arguments(std::meta::info type) {
    return ::foundation::reflect::template_annotations_of(type, ^^by_arguments).count != 0;
}

// The annotations of one complete class.  A walk asks for some of them, and a
// class with no annotation answers each question with one read.
class StatedMarks {
public:
    consteval explicit StatedMarks(std::meta::info type)
        : type_{type}, has_any_{::foundation::reflect::has_annotations(type)} {}

    [[nodiscard]] consteval bool has(std::meta::info annotation) const { return has_any_ && states(type_, annotation); }

    // The type arguments that the class owns (rule 6).
    [[nodiscard]] consteval OwnedArguments owned() const {
        return has_any_ ? owned_arguments_of(type_) : OwnedArguments{};
    }

private:
    std::meta::info type_{};
    bool has_any_ = false;
};

// The type arguments of a class that it owns, as the nodes of the walk of
// foundation/reflect/TypeComponents.h.  Complexity: linear in the template
// arguments of the class.
[[nodiscard]] consteval ::foundation::reflect::TypeNodeList owned_argument_nodes(std::meta::info type,
                                                                                 OwnedArguments owned) {
    namespace refl = ::foundation::reflect;
    refl::TypeNodeList nodes;
    if (!owned.is_stated() || !std::meta::has_template_arguments(type)) return nodes;
    std::size_t position = 0;
    for (const refl::TypeNode& argument : refl::argument_components_of(refl::TypeNode{type, true})) {
        if (owned.owns(position) && !argument.is_value_argument) nodes.push_back(argument);
        ++position;
    }
    return nodes;
}

// Each function below has no constant definition.  A call to one stops the
// constant evaluation, and the diagnostic names it (the opaque types).
void a_registry_of_transfer_facts_has_no_seal() noexcept;
void a_registry_of_transfer_facts_has_two_seals() noexcept;
void a_statement_of_transfer_facts_stands_outside_its_seal() noexcept;
void a_class_has_two_statements_of_transfer_facts() noexcept;

[[nodiscard]] consteval bool is_variable_of(std::meta::info member, std::meta::info type) {
    return std::meta::is_variable(member) && std::meta::remove_cvref(std::meta::type_of(member)) == type;
}

// The registry of the class, the namespace transfer_facts in the namespace
// of the class, or a null reflection when there is none.  Complexity: linear
// in the members of the namespace of the class.
[[nodiscard]] consteval std::meta::info registry_of(std::meta::info type) {
    const std::meta::info scope = std::meta::parent_of(type);
    if (!std::meta::is_namespace(scope)) return std::meta::info{};
    const std::meta::info registry =
        ::foundation::reflect::member_named_in(scope, std::meta::access_context::unprivileged(), "transfer_facts");
    if (registry == std::meta::info{} || !std::meta::is_namespace(registry) || std::meta::is_namespace_alias(registry))
        return std::meta::info{};
    return registry;
}

// The statement of the class, read from its registry, or a statement with no
// type when the registry states nothing of it (the opaque types).  A fault of
// the registry stops the build.  Complexity: linear in the members of the
// namespace of the class and of the registry.
[[nodiscard]] consteval opaque_facts statement_of(std::meta::info type) {
    const std::meta::info registry = registry_of(type);
    if (registry == std::meta::info{}) return opaque_facts{};
    const std::meta::info bare = std::meta::dealias(type);
    opaque_facts found{};
    std::size_t statements = 0;
    std::size_t seals = 0;
    std::size_t sealed = 0;
    static_cast<void>(::foundation::reflect::find_member(
        registry, std::meta::access_context::unprivileged(), [&](std::meta::info member) {
            if (is_variable_of(member, ^^opaque_seal)) {
                ++seals;
                sealed = std::meta::extract<opaque_seal>(member).count;
                return false;
            }
            if (!is_variable_of(member, ^^opaque_facts)) return false;
            ++statements;
            const opaque_facts statement = std::meta::extract<opaque_facts>(member);
            if (std::meta::dealias(statement.type) != bare) return false;
            if (found.type != std::meta::info{}) a_class_has_two_statements_of_transfer_facts();
            found = statement;
            return false;
        }));
    if (seals == 0) a_registry_of_transfer_facts_has_no_seal();
    if (seals > 1) a_registry_of_transfer_facts_has_two_seals();
    if (statements != sealed) a_statement_of_transfer_facts_stands_outside_its_seal();
    return found;
}

// True when the statement of a class that is only declared gives the
// property (the opaque types).  Without a statement, the class holds none.
[[nodiscard]] consteval bool is_stated(std::meta::info type, Property property) {
    const opaque_facts statement = statement_of(type);
    if (statement.type == std::meta::info{}) return false;
    return property == Property::Share ? statement.is_shareable : statement.is_sendable;
}

// The annotation that states the property, and the one that refuses it.
// sendable{} and not_sendable{} state SendableBeside and SendableOwned too
// (the value beside its sender, the value that outlives its sender).
[[nodiscard]] consteval std::meta::info stating_annotation(Property property) {
    return property == Property::Share ? ^^shareable : ^^sendable;
}

[[nodiscard]] consteval std::meta::info refusing_annotation(Property property) {
    return property == Property::Share ? ^^not_shareable : ^^not_sendable;
}

[[nodiscard]] consteval bool is_class_or_union(std::meta::info type) {
    return std::meta::is_class_type(type) || std::meta::is_union_type(type);
}

// The first type argument of a cell of a payload (the annotations), or a null
// reflection when the class names no type argument.
[[nodiscard]] consteval std::meta::info payload_of_cell(std::meta::info cell) {
    namespace refl = ::foundation::reflect;
    if (!std::meta::has_template_arguments(cell)) return std::meta::info{};
    const refl::TypeNodeList arguments = refl::argument_components_of(refl::TypeNode{cell, true});
    if (arguments.empty() || arguments.begin()->is_value_argument) return std::meta::info{};
    return arguments.begin()->type;
}

// The depth of the walk of a closed class (the build of a token).  A walk that
// needs more levels counts the class as open, so the check fails closed.
inline constexpr int closed_walk_depth = 4;

// True when the class has the shape of a token (the proof of a door): it
// states thread_bound{}, or it carries authority{} and does not copy.
[[nodiscard]] consteval bool has_token_shape(std::meta::info bare) {
    if (!is_class_or_union(bare) || !std::meta::is_complete_type(bare)) return false;
    if (states(bare, ^^thread_bound)) return true;
    return states(bare, ^^::foundation::linear::authority) && !std::meta::is_copy_constructible_type(bare);
}

// True when a public constructor or constructor template of the class, other
// than a copy or a move constructor, is not deleted.  A class with no such
// constructor is a key: only its friends and its own members build it.
[[nodiscard]] consteval bool has_public_maker(std::meta::info bare) {
    const std::meta::info maker =
        ::foundation::reflect::find_member(bare, std::meta::access_context::unprivileged(), [](std::meta::info member) {
            if (std::meta::is_constructor_template(member)) return true;
            if (!std::meta::is_constructor(member) || std::meta::is_deleted(member)) return false;
            return !std::meta::is_copy_constructor(member) && !std::meta::is_move_constructor(member);
        });
    return maker != std::meta::info{};
}

[[nodiscard]] consteval bool is_closed_class(std::meta::info bare, int depth);

// True when a parameter of a public constructor needs a value that no other
// thread can make (the build of a token).  The class of the parameter is
// closed, and the parameter has no default argument.  A value or an rvalue
// reference takes an object that the caller gives up.  An lvalue reference
// borrows an object that each thread can hold, so it counts only for a token
// or a key, which no other thread holds.
[[nodiscard]] consteval bool is_gating_parameter(std::meta::info parameter, int depth) {
    if (std::meta::has_default_argument(parameter)) return false;
    const std::meta::info type = std::meta::type_of(parameter);
    const std::meta::info bare = ::foundation::reflect::bare_type(type);
    if (!is_closed_class(bare, depth)) return false;
    if (!std::meta::is_lvalue_reference_type(type)) return true;
    return has_token_shape(bare) || !has_public_maker(bare);
}

// The constructors that open_constructor_of reads: each public one, or each
// public one that a using declaration of a derived class inherits, which is
// no default, copy or move constructor.
enum class MakerSet : unsigned char {
    own = 0,
    inherited = 1,
};

// True when a public constructor of the set takes no gating parameter, or a
// public constructor template exists (the build of a token).  The check
// cannot read the parameters of a template, so a template opens the class.
[[nodiscard]] consteval bool has_open_constructor(std::meta::info bare, int depth, MakerSet set) {
    namespace refl = ::foundation::reflect;
    const std::meta::info open =
        refl::find_member(bare, std::meta::access_context::unprivileged(), [depth, set](std::meta::info member) {
            if (std::meta::is_constructor_template(member)) return true;
            if (!std::meta::is_constructor(member) || std::meta::is_deleted(member)) return false;
            if (std::meta::is_copy_constructor(member) || std::meta::is_move_constructor(member)) return false;
            if (set == MakerSet::inherited && std::meta::is_default_constructor(member)) return false;
            const std::meta::info gate = refl::find_parameter(
                member, [depth](std::meta::info parameter) { return is_gating_parameter(parameter, depth - 1); });
            return gate == std::meta::info{};
        });
    return open != std::meta::info{};
}

// True when no code outside the friends and the members of the class can
// build an object of it from nothing (the build of a token).  GCC 16 shows no
// inherited constructor, so a public constructor of a base that a using
// declaration can inherit makes the class open when no parameter gates it.
// Complexity: linear in the public members of the class and of its bases,
// times the parameters of each constructor, to closed_walk_depth levels.
[[nodiscard]] consteval bool is_closed_class(std::meta::info bare, int depth) {
    namespace refl = ::foundation::reflect;
    if (depth <= 0 || !is_class_or_union(bare) || !std::meta::is_complete_type(bare)) return false;
    const refl::TypeNodeList parts = refl::member_components_of(refl::TypeNode{bare, true});
    // An aggregate initialization builds each part that it names, and each
    // other part from its default member initializer or from {}.  So one
    // closed part with no default member initializer closes the class.
    if (std::meta::is_aggregate_type(bare)) {
        for (const refl::TypeNode& part : parts) {
            const bool has_initializer =
                part.member != std::meta::info{} && std::meta::has_default_member_initializer(part.member);
            if (!has_initializer && is_closed_class(part.type, depth - 1)) return true;
        }
        return false;
    }
    if (has_open_constructor(bare, depth, MakerSet::own)) return false;
    for (const refl::TypeNode& part : parts) {
        if (part.member == std::meta::info{} && has_open_constructor(part.type, depth, MakerSet::inherited)) {
            return false;
        }
    }
    return true;
}

// True when the type is one of the own types of the owner (the proof of a
// door): the owner, a member class of it, or a type that a public member
// alias of it names.  Complexity: linear in the members of the owner.
[[nodiscard]] consteval bool is_own_type_of(std::meta::info owner, std::meta::info candidate) {
    namespace refl = ::foundation::reflect;
    const std::meta::info bare = refl::bare_type(candidate);
    if (bare == owner) return true;
    if (is_class_or_union(bare) && std::meta::parent_of(bare) == owner) return true;
    const std::meta::info alias =
        refl::find_member(owner, std::meta::access_context::unprivileged(), [bare](std::meta::info member) {
            return std::meta::is_type_alias(member) && std::meta::dealias(member) == bare;
        });
    return alias != std::meta::info{};
}

// True when the token is tied to the owner (the proof of a door): it is an own
// type of the owner, or one of its type arguments is one.
[[nodiscard]] consteval bool is_tied_to(std::meta::info token, std::meta::info owner) {
    namespace refl = ::foundation::reflect;
    if (is_own_type_of(owner, token)) return true;
    if (!std::meta::has_template_arguments(token)) return false;
    for (const refl::TypeNode& argument : refl::argument_components_of(refl::TypeNode{token, true})) {
        if (!argument.is_value_argument && is_own_type_of(owner, argument.type)) return true;
    }
    return false;
}

// True when the function or the function template is consteval.  GCC 16
// gives no query for it.  The text of display_string_of of a consteval
// function holds the word consteval before the qualified name: at the start,
// or after the head and the requires clause of a template.  No type and no
// name holds that word.  So the test reads the text, and a text of another
// form reads as not consteval.  A change of the text of GCC then makes the
// check of refers_static{} refuse StaticText, so the check fails closed, and
// the check file of foundation/Transfer.h pins the text.  The text becomes an array of
// static storage, so the test reads its characters with no type of the
// standard library.  Complexity: linear in the length of the text, times the
// length of the word.
[[nodiscard]] consteval bool is_consteval_function(std::meta::info function) {
    const char* const text =
        std::meta::extract<const char*>(std::meta::reflect_constant_string(std::meta::display_string_of(function)));
    const char* const word = "consteval ";
    for (std::size_t at = 0; text[at] != '\0'; ++at) {
        if (at != 0 && text[at - 1] != ' ') continue;
        std::size_t matched = 0;
        while (word[matched] != '\0' && text[at + matched] == word[matched]) {
            ++matched;
        }
        if (word[matched] == '\0') return true;
    }
    return false;
}

// The depth of the walk of the parameters of a door of a class that states
// refers_static{} (the constructors of static storage).  A walk deeper than it
// counts as open, so the check fails closed.
inline constexpr int static_walk_depth = 4;

[[nodiscard]] consteval std::meta::info first_open_static_part(std::meta::info type, int depth);

// True when the parameter type is a key tied to the owner (the constructors of
// static storage): a closed class that no default constructor of the public
// builds, with the owner as its own type or as a type argument, such as
// atomic_word_key<StaticText>.  Only the stated maker of the key builds one.
[[nodiscard]] consteval bool is_key_of(std::meta::info bare, std::meta::info owner) {
    return is_class_or_union(bare) && std::meta::is_complete_type(bare) && is_closed_class(bare, closed_walk_depth)
        && !std::meta::is_default_constructible_type(bare) && is_tied_to(bare, owner);
}

// True when the member function can write an object of the class: a function
// or a function template that is static or not const, other than a
// constructor, a destructor, and a copy or a move assignment, which copy only
// the pointers of another object of the class.
[[nodiscard]] consteval bool is_writing_function(std::meta::info member) {
    const bool is_template = std::meta::is_function_template(member);
    if (!std::meta::is_function(member) && !is_template) return false;
    if (std::meta::is_constructor(member) || std::meta::is_constructor_template(member)) return false;
    if (is_template) return true;
    if (std::meta::is_destructor(member) || std::meta::is_copy_assignment(member)
        || std::meta::is_move_assignment(member)) {
        return false;
    }
    return std::meta::is_static_member(member) || !std::meta::is_const(member);
}

// True when the door, a constructor or a writing member function, gives the
// class only pointers that a constant expression made (the constructors of
// static storage): it is consteval, a copy or a move constructor, or deleted;
// it takes a key tied to the class; or each of its parameters is a class
// whose own parts pass this rule.
[[nodiscard]] consteval bool is_static_door(std::meta::info door, std::meta::info owner, int depth) {
    namespace refl = ::foundation::reflect;
    if (is_consteval_function(door)) return true;
    if (std::meta::is_function_template(door)) return false;
    if (std::meta::is_deleted(door) || std::meta::is_copy_constructor(door) || std::meta::is_move_constructor(door)) {
        return true;
    }
    bool has_parameter = false;
    bool is_each_static = true;
    const std::meta::info key =
        refl::find_parameter(door, [owner, depth, &has_parameter, &is_each_static](std::meta::info parameter) {
            has_parameter = true;
            const std::meta::info bare = refl::bare_type(std::meta::type_of(parameter));
            if (is_key_of(bare, owner)) return true;
            const bool is_static_class = depth > 1 && is_class_or_union(bare) && std::meta::is_complete_type(bare)
                                      && first_open_static_part(bare, depth - 1) == std::meta::info{};
            is_each_static = is_each_static && is_static_class;
            return false;
        });
    if (key != std::meta::info{}) return true;
    return has_parameter && is_each_static;
}

// The first part of the class that can give it a pointer that no constant
// expression made (the constructors of static storage): a base, a data member
// that is not private or that is mutable, a constructor or a writing member
// function that fails is_static_door, or the class itself when an aggregate
// initialization or a default constructor that the class does not declare
// builds it.  A null reflection when each part passes.  Complexity: linear in
// the members of the class, times the parameters of each door, to
// static_walk_depth levels.
[[nodiscard]] consteval std::meta::info first_open_static_part(std::meta::info type, int depth) {
    namespace refl = ::foundation::reflect;
    if (std::meta::is_aggregate_type(type)) return type;
    for (const refl::TypeNode& part : refl::member_components_of(refl::TypeNode{type, true})) {
        if (part.member == std::meta::info{}) return part.type;
        if (!std::meta::is_private(part.member) || part.is_mutable) return part.member;
    }
    bool has_default = false;
    const std::meta::info open = refl::find_member(
        type, std::meta::access_context::unchecked(), [type, depth, &has_default](std::meta::info member) {
            const bool is_constructor = std::meta::is_constructor(member);
            const bool is_door =
                is_constructor || std::meta::is_constructor_template(member) || is_writing_function(member);
            if (!is_door) return false;
            has_default = has_default || (is_constructor && std::meta::is_default_constructor(member));
            return !is_static_door(member, type, depth);
        });
    if (open != std::meta::info{}) return open;
    if (!has_default && std::meta::is_default_constructible_type(type)) return type;
    return std::meta::info{};
}

// The refusal of a part of a class that states refers_static{} (the
// constructors of static storage).  The walk reads a specialization of the
// variable below, which stops the build.  Its three messages give the rule,
// the class and the part, or the class again when an aggregate initialization
// or an undeclared default constructor builds it.
template <std::meta::info Class, std::meta::info Part>
consteval bool refuse_open_static_part() {
    static_assert(Class == std::meta::info{},
                  "transfer: a class states refers_static{}, so each pointer that it holds names static storage, but "
                  "a part of it can give it a pointer that no constant expression made.  Each data member is "
                  "private and not mutable, the class has no base, and each constructor and each member function "
                  "that can write the class is consteval, a copy or a move constructor, or deleted, takes a key "
                  "tied to the class, or takes only classes whose parts pass the same rule.  An aggregate and a "
                  "class with a default constructor that it does not declare refuse too (the constructors of static "
                  "storage of foundation/Transfer.h).  The next two messages name the class and the part");
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Class));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Part));
    return false;
}

template <std::meta::info Class, std::meta::info Part>
inline constexpr bool open_static_part_refusal = refuse_open_static_part<Class, Part>();

// Stops the build when a class that states refers_static{} has a part that
// can give it a pointer that no constant expression made (the constructors of
// static storage).  TypeParts of foundation/core/TypeParts.h reads the mark
// only on a class of the base, and it runs this check there.
consteval void check_refers_static_statement(std::meta::info type) {
    const std::meta::info open = first_open_static_part(type, static_walk_depth);
    if (open == std::meta::info{}) return;
    const std::meta::info arguments[] = {std::meta::reflect_constant(type), std::meta::reflect_constant(open)};
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^open_static_part_refusal, arguments)));
}

}  // namespace detail

}  // namespace foundation::transfer
