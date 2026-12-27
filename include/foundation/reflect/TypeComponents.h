#pragma once

// The types a value holds, read by reflection.
//
// Three gates ask one question of a type: does it hold something of a
// given kind anywhere inside it.  The throws gate asks it of a callable,
// the extract gate asks it of a payload that could convey authority, and
// the payload row asks it of a channel payload that could carry an effect
// row.  A walk over the template arguments alone answers for a wrapper
// that names what it holds.  It does not answer for a plain class that
// holds it in a member, or for a template whose parameters are not all
// types, and those shapes slipped past each gate.  This header gives the
// one step of the walk that all three read.
//
// One step lists the components of a type:
//
//   * the element of a pointer, a reference or an array;
//   * the return type and each parameter type of a function type, which
//     the walk reaches through a pointer, a reference or a template
//     argument;
//   * the class and the member type of a pointer to member;
//   * each type argument of a class template specialization, and the
//     type of each value argument;
//   * each base and each non-static data member of a class, when the
//     walk may read its members.
//
// A function hands out its return type, and it can write through a
// parameter.  A pointer to member is a function from its class to its
// member, so both parts are components by the same rule.
//
// A template template argument is not a type, and the walk skips it.  A
// member alias is a declaration, not a component, and the walk does not
// read it.
//
// When the walk may read members.  A read of the members of a class
// template specialization instantiates it, and an instantiation can stop
// the build with a static assertion that belongs to that template.  So
// the walk reads members only where the type is already complete:
//
//   * the root, which a caller holds by value;
//   * each base and each by-value member of a type whose members the walk
//     read, because a complete class has complete by-value members;
//   * the element of an array whose members the walk may read;
//   * a class that is not a specialization and that is complete, because
//     the completeness query instantiates nothing for such a class.
//
// Elsewhere the walk reads the template arguments and stops.  That is a
// type argument, a value argument, the element of a pointer or a
// reference, a return or a parameter type, or a part of a pointer to
// member, when that type is a specialization.
//
// The instantiating read.  A gate that must see every member can ask the
// walk to read each specialization that it reaches other than by value.
// The completeness query then
// instantiates the specialization, and a template with no definition
// here stays unreadable.  The read has two costs:
//
//   * an instantiation that fails stops the build, with the diagnostic of
//     the template that failed and not of the gate;
//   * the instantiation occurs at the point of the query, so an explicit
//     specialization of the same arguments after that point is
//     ill-formed.  GCC reports it as a specialization after
//     instantiation, and a fixture of the delegation query pins that.
//
// A class that is complete in one translation unit and only declared in
// a different one reads differently in the two.  A gate that uses the
// instantiating read must refuse an unreadable class with a compile
// error, and must not answer with a value, so that no two linked units
// hold different answers.
//
// What the walk cannot see, stated rather than implied:
//
//   * in the default read, a member of a specialization that the walk
//     reaches other than by value, when the arguments do not also name
//     that member;
//   * a value behind type erasure, as in std::function or std::any, where
//     the type of the held value is not part of the static type.
//
// A capture of a lambda is a member of its closure type.  The sixth GCC
// patch (utils/toolchain/gcc/patches/) shows the field of each capture to a
// read with unchecked access, which member_components_of does, and the check
// file of this header pins that.  A compiler without the patch shows no
// field, and holds_unreadable_state then names the closure, so a gate that
// refuses an unreadable class fails closed.

#include <foundation/Brand.h>

#include <cstddef>
#include <meta>
#include <vector>

namespace foundation::reflect {

// One node of the walk: a type, whether the walk may read its members
// without an instantiation, and whether its parent holds a value of it.
// That fact is true only for a base and for a member that is not a
// reference, which member_components_of gives.
//
// The type of a node is bare (bare_type), so four more facts keep what the
// declaration said: a reference, a const object (the referent of a
// reference, the element of a pointer, or the type itself), a member
// declared mutable, and the type of a value argument of a specialization
// in place of a type argument.  The rules of foundation/Transfer.h read
// them.  A node of a data member names the member, and each other node
// names none.
struct TypeNode {
    std::meta::info type{};
    bool may_read_members = false;
    bool is_held_by_value = false;
    bool was_reference = false;
    bool was_const = false;
    bool is_mutable = false;
    bool is_value_argument = false;
    std::meta::info member{};
};

// The nodes that one step of the walk lists, in a growable array.
//
// The list is a class and not std::vector.  The two functions below that
// fill it are not templates, so no translation unit can specialize an
// answer.  GCC instantiates each member of std::vector that the body of
// such a function calls, in each includer, at about 40 M instructions.
// The members of this class are not templates.
//
// The list allocates its array in the constant evaluation and frees it
// when the list ends.  A read goes through a pointer.  Complexity:
// amortized constant for each push_back.
class TypeNodeList {
public:
    consteval TypeNodeList() noexcept = default;
    consteval TypeNodeList(TypeNodeList&& other) noexcept
        : nodes_{other.nodes_}, size_{other.size_}, capacity_{other.capacity_} {
        other.nodes_ = nullptr;
        other.size_ = 0;
        other.capacity_ = 0;
    }
    TypeNodeList(const TypeNodeList&) = delete("a list owns its array, so a copy would free the array two times");
    TypeNodeList& operator=(const TypeNodeList&) = delete("a list owns its array, so a copy would free the array two "
                                                          "times");
    TypeNodeList& operator=(TypeNodeList&&) = delete("a list is filled one time and then read, never assigned");
    // A destructor cannot be consteval.  A TypeNode holds a reflection, so
    // a list exists only in a constant evaluation, and the branch is the
    // only path.
    constexpr ~TypeNodeList() {
        if consteval {
            delete[] nodes_;
        }
    }

    consteval void push_back(TypeNode node) {
        if (size_ == capacity_) grow_();
        nodes_[size_] = node;
        ++size_;
    }

    [[nodiscard]] consteval const TypeNode* begin() const noexcept { return nodes_; }
    [[nodiscard]] consteval const TypeNode* end() const noexcept { return nodes_ + size_; }
    [[nodiscard]] consteval std::size_t size() const noexcept { return size_; }
    [[nodiscard]] consteval bool empty() const noexcept { return size_ == 0; }

private:
    // Doubles the capacity, and moves each node into the new array.
    // Complexity: linear in the number of nodes.
    consteval void grow_() {
        const std::size_t capacity = capacity_ == 0 ? 8 : 2 * capacity_;
        TypeNode* const nodes = new TypeNode[capacity];
        for (std::size_t index = 0; index < size_; ++index)
            nodes[index] = nodes_[index];
        delete[] nodes_;
        nodes_ = nodes;
        capacity_ = capacity;
    }

    TypeNode* nodes_ = nullptr;
    std::size_t size_ = 0;
    std::size_t capacity_ = 0;
};

// The type with each alias, cv qualifier and reference removed.
[[nodiscard]] consteval std::meta::info bare_type(std::meta::info type) {
    return std::meta::dealias(std::meta::remove_cvref(std::meta::dealias(type)));
}

namespace detail {

// The class of a pointer to member.  The meta header gives no query for
// it, so a deduction takes the type apart.  The deduction is a member of a
// class that is not a template, so no other file can add an overload of it
// or specialize the class.  An explicit specialization of the member keeps
// the return type of the template, so no file can change the class that
// the deduction gives.  A pointer to a member function matches too.
struct member_pointer_parts_ {
    template <typename Member, typename Class>
    static Class* class_of(Member Class::*) noexcept;

    // The member type, as the argument of the return type.  For a pointer
    // to a member function, the member type is the function type with its
    // cv and reference qualifiers.  Only a decltype names the member, so no
    // call runs its body.
    template <typename Member, typename Class>
    [[nodiscard]] static constexpr std::type_identity<Member> member_of(Member Class::* /*pointer*/) noexcept {
        return {};
    }
};

template <typename Pointer>
using member_pointer_class_pointer_ = decltype(member_pointer_parts_::class_of(Pointer{}));

template <typename Pointer>
using member_pointer_member_type_ = typename decltype(member_pointer_parts_::member_of(Pointer{}))::type;

}  // namespace detail

// The class of a pointer to member, or a null reflection for a type that
// is not a pointer to member.
[[nodiscard]] consteval std::meta::info member_pointer_class_of(std::meta::info type) {
    const std::meta::info pointer = std::meta::dealias(std::meta::remove_cv(type));
    if (!std::meta::is_member_pointer_type(pointer)) return std::meta::info{};
    return std::meta::remove_pointer(
        std::meta::dealias(std::meta::substitute(^^detail::member_pointer_class_pointer_, {pointer})));
}

// The member type of a pointer to member, or a null reflection for a type
// that is not a pointer to member.
[[nodiscard]] consteval std::meta::info member_pointer_member_of(std::meta::info type) {
    const std::meta::info pointer = std::meta::dealias(std::meta::remove_cv(type));
    if (!std::meta::is_member_pointer_type(pointer)) return std::meta::info{};
    return std::meta::dealias(std::meta::substitute(^^detail::member_pointer_member_type_, {pointer}));
}

// How the walk reads a class template specialization that it reaches
// other than by value.  The head of this header states the costs of the
// instantiating read.
enum class SpecializationRead : unsigned char {
    // Read its template arguments only.  Nothing is instantiated.
    ArgumentsOnly,
    // Instantiate it, and read its members too.
    Instantiating,
};

// True when a read of the members of `type` needs no instantiation: a
// class or union that is not a specialization and that is complete.
[[nodiscard]] consteval bool members_readable_without_instantiation(std::meta::info type) {
    const std::meta::info bare = bare_type(type);
    if (!std::meta::is_class_type(bare) && !std::meta::is_union_type(bare)) return false;
    if (std::meta::has_template_arguments(bare)) return false;
    return std::meta::is_complete_type(bare);
}

// The node for a type that the walk reaches other than by value.  In the
// instantiating read, the completeness query instantiates a
// specialization, and answers false for a template with no definition.
[[nodiscard]] consteval TypeNode node_reached_indirectly(std::meta::info type,
                                                         SpecializationRead read = SpecializationRead::ArgumentsOnly) {
    const std::meta::info declared = std::meta::dealias(type);
    const bool was_reference = std::meta::is_reference_type(declared);
    const bool was_const = std::meta::is_const_type(std::meta::remove_reference(declared));
    const std::meta::info bare = bare_type(type);
    const bool is_class = std::meta::is_class_type(bare) || std::meta::is_union_type(bare);
    if (read == SpecializationRead::Instantiating && is_class && std::meta::has_template_arguments(bare)) {
        return TypeNode{bare, std::meta::is_complete_type(bare), false, was_reference, was_const};
    }
    return TypeNode{bare, members_readable_without_instantiation(bare), false, was_reference, was_const};
}

// True for the life of one call: a specialization of CallLife of
// foundation/Brand.h.  Its arguments name the call and the bodies that the call
// runs, and the empty life holds no value of them.
[[nodiscard]] consteval bool is_call_life(std::meta::info type) {
    const std::meta::info bare = std::meta::remove_cv(type);
    return std::meta::has_template_arguments(bare) && std::meta::template_of(bare) == ^^::foundation::brand::CallLife;
}

// The components one step below `type` that need no read of its
// members: the element of a pointer, a reference or an array, the return
// and parameter types of a function type, the class and the member type
// of a pointer to member, and each template argument.  An array element
// inherits `may_read_members`, because the element of a complete array is
// complete.  The life of a call has no component (is_call_life).  A walk that
// read its arguments would reach the captures of a body through each brand of
// the call, such as the brand of a view that a different body captures.
// Complexity: linear in the number of parameters or template arguments.
[[nodiscard]] consteval TypeNodeList
argument_components_of(TypeNode node, SpecializationRead read = SpecializationRead::ArgumentsOnly) {
    TypeNodeList components;
    const std::meta::info type = bare_type(node.type);

    if (std::meta::is_pointer_type(type)) {
        components.push_back(node_reached_indirectly(std::meta::remove_pointer(type), read));
        return components;
    }
    if (std::meta::is_array_type(type)) {
        components.push_back(TypeNode{bare_type(std::meta::remove_all_extents(type)), node.may_read_members});
        return components;
    }
    if (std::meta::is_function_type(type)) {
        components.push_back(node_reached_indirectly(std::meta::return_type_of(type), read));
        for (const std::meta::info parameter : std::meta::parameters_of(type)) {
            components.push_back(node_reached_indirectly(parameter, read));
        }
        return components;
    }
    if (std::meta::is_member_pointer_type(type)) {
        components.push_back(node_reached_indirectly(member_pointer_class_of(type), read));
        components.push_back(node_reached_indirectly(member_pointer_member_of(type), read));
        return components;
    }
    if (!std::meta::has_template_arguments(type) || is_call_life(type)) return components;

    for (const std::meta::info argument : std::meta::template_arguments_of(type)) {
        if (std::meta::is_type(argument)) {
            components.push_back(node_reached_indirectly(argument, read));
        } else if (std::meta::is_value(argument) || std::meta::is_object(argument)) {
            TypeNode value_type = node_reached_indirectly(std::meta::type_of(argument), read);
            value_type.is_value_argument = true;
            components.push_back(value_type);
        }
    }
    return components;
}

// The bases and the non-static data members of a class or union whose
// members the walk may read: first each base, and then each data member in
// declaration order, as a node that names its member.  This is the one read
// of the members of a class.  The read is unchecked: it sees a private
// member, and the capture fields of a closure show only to an unchecked
// access, so no splice from outside the closure reads or writes a capture
// (the sixth patch of GCC).  foundation/Closure.h reads the captures of a
// lambda through it.  For a specialization this read instantiates the
// class, so the caller must know it is complete.  Complexity: linear in the
// number of bases and members.
[[nodiscard]] consteval TypeNodeList member_components_of(TypeNode node,
                                                          SpecializationRead read = SpecializationRead::ArgumentsOnly) {
    TypeNodeList components;
    const std::meta::info type = bare_type(node.type);
    if (!node.may_read_members) return components;
    if (!std::meta::is_class_type(type) && !std::meta::is_union_type(type)) return components;

    for (const std::meta::info base : std::meta::bases_of(type, std::meta::access_context::unchecked())) {
        components.push_back(TypeNode{bare_type(std::meta::type_of(base)), true, true});
    }
    for (const std::meta::info member :
         std::meta::nonstatic_data_members_of(type, std::meta::access_context::unchecked())) {
        const std::meta::info member_type = std::meta::type_of(member);
        TypeNode part{};
        if (std::meta::is_reference_type(member_type)) {
            part = node_reached_indirectly(member_type, read);
        } else {
            part = TypeNode{bare_type(member_type),
                            true,
                            true,
                            false,
                            std::meta::is_const_type(member_type),
                            std::meta::is_mutable_member(member)};
        }
        part.member = member;
        components.push_back(part);
    }
    return components;
}

// True for a class whose state the walk cannot read: complete, not
// empty, and with no reflected base and no reflected non-static data
// member.  A class that holds only unnamed bit-fields has this shape,
// because an unnamed bit-field is not a member.  A lambda with captures
// has it on a compiler without the sixth GCC patch, which shows no capture
// field, so a gate that reads this fails closed there.  A gate that
// must know what a class holds refuses such a class.  The query reads
// members only where the node says `may_read_members`.
//
// A specialization answers false with no read.  A closure type is never
// a specialization, and the completeness query would instantiate a
// specialization that a walk promises to read for its arguments only.
[[nodiscard]] consteval bool holds_unreadable_state(TypeNode node) {
    const std::meta::info type = bare_type(node.type);
    if (!node.may_read_members) return false;
    if (!std::meta::is_class_type(type) && !std::meta::is_union_type(type)) return false;
    if (std::meta::has_template_arguments(type)) return false;
    if (!std::meta::is_complete_type(type) || std::meta::is_empty_type(type)) return false;
    return member_components_of(TypeNode{type, true}).empty();
}

// The first node that `Predicate` accepts: the root or a node the walk
// reaches from it.  A node with a null type is the answer when
// `Predicate` accepts no node.  `Predicate` is a consteval callable that
// takes a TypeNode and returns bool.  A predicate that reads a member of
// the type, or asks a trait that instantiates it, must do so only when
// the node says `may_read_members`.
//
// The root is read with its members, because the caller holds a value
// of it, so the root must be complete.  The walk reads the arguments of
// a node before its members, and it stops at the first node that
// `Predicate` accepts.  A root whose arguments already answer is
// therefore never instantiated.
//
// The walk visits each node once, so a type that reaches itself through
// a pointer ends the walk.  `Read` selects the read of a specialization
// that the walk reaches other than by value.  Complexity: linear in the
// number of distinct nodes, times the cost of the visited-list scan.
template <auto Predicate, SpecializationRead Read = SpecializationRead::ArgumentsOnly>
[[nodiscard]] consteval TypeNode first_component_satisfying(std::meta::info root) {
    struct Step {
        TypeNode node{};
        bool reads_members = false;
    };
    std::vector<Step> pending{Step{TypeNode{bare_type(root), true}, false}};
    TypeNodeList visited;
    while (!pending.empty()) {
        const Step step = pending.back();
        pending.pop_back();
        if (step.reads_members) {
            for (const TypeNode& component : member_components_of(step.node, Read)) {
                pending.push_back(Step{component, false});
            }
            continue;
        }
        bool was_visited = false;
        for (const TypeNode& seen : visited) {
            if (seen.type == step.node.type && (seen.may_read_members || !step.node.may_read_members)) {
                was_visited = true;
                break;
            }
        }
        if (was_visited) continue;
        visited.push_back(step.node);
        if (Predicate(step.node)) return step.node;
        // The member read is pushed first, so the stack runs it after
        // every argument and its whole subtree.
        if (step.node.may_read_members) pending.push_back(Step{step.node, true});
        for (const TypeNode& component : argument_components_of(step.node, Read)) {
            pending.push_back(Step{component, false});
        }
    }
    return TypeNode{};
}

// True when `Predicate` accepts the root or a node the walk reaches from
// it.  The walk and its limits are those of first_component_satisfying.
template <auto Predicate, SpecializationRead Read = SpecializationRead::ArgumentsOnly>
[[nodiscard]] consteval bool any_component_satisfies(std::meta::info root) {
    return first_component_satisfying<Predicate, Read>(root).type != std::meta::info{};
}

}  // namespace foundation::reflect
