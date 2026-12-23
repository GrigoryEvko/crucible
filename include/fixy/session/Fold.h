#pragma once

// The transition algebra: one fold over a protocol spine.
//
// A protocol is a type built from combinators.  Duality, sequential
// composition, well-formedness and the refinement preorder are each an
// algebra that this header folds over that type.  The fold decomposes a
// node in one place, so a combinator is known to every operation, or to
// none.
//
// This algebra is a peer of Graded and not an instance of it.  A graded
// value carries one grade, and its order is covariant in that grade.
// The refinement preorder of a protocol has mixed variance: a payload
// that a node sends is covariant, and a payload that a node receives is
// contravariant.  A single lattice order cannot state that, so each
// registration states the variance of each of its positions.
//
// fixy/session/Registry.h gives the registration contract, the seal and
// the coherence of a registration.  This header gives the node of a type,
// the members of a node, the fold, and the algebras.  fixy/session/Wire.h
// gives the wire word of a choice, and fixy/session/Refinement.h gives the
// refinement preorder over the type graph.
//
// ── Branches and labels ───────────────────────────────────────────────
//
// An endpoint picks a label branch with a wire word, and the peer
// dispatches on that word.  The word comes from one of two sources:
//
//   keyed       Each label branch names a label key.  The word of a
//               branch is the label word of its key: the stable type id
//               of the key, with the top bit set.  Both endpoints read
//               the word from the type of the label, so an order of the
//               branches is not part of the wire.
//   positional  No label branch names a key.  The word of a branch is
//               its position.  A different order of the same branches is
//               then a different choice.
//
// The top bit keeps the two kinds of word apart: a position never has
// it, and a label word always has it.  A label word is stable where the
// stable type id is stable: across the translation units of one build,
// and across rebuilds with one toolchain (foundation/reflect/Hash.h).
//
// A branch that is no label has no word on the wire.  The endpoint
// enters it on an event, for example the detection of a crash, and
// finds it by its payload.  So refinement matches such a branch by its
// payload, wherever it stands.  Seven rules keep the kinds apart:
//
//   1. Each choice has one label branch or more.  An empty internal
//      choice has no branch to pick, and an empty external choice has
//      no label the peer can send, so a handle there is stuck.  Under
//      the branch rule such a choice also refines each larger internal
//      choice, and a substitute of that type never sends.  The choice
//      types of Gay and Hole (2005) have one label or more.
//   2. In an input choice, no label branch follows a branch that is no
//      label, so the position of each label branch is its position among
//      the label branches.  An output choice has no branch that is no
//      label.
//   3. No two branches that are no label receive the same payload, and
//      no two label branches name the same `label_key`, so each match
//      is unique.
//   4. Either each label branch of a choice names a key, or none does.
//      A choice that mixes the two has no single kind of wire word.
//   5. No two label words of one choice are equal.  Two distinct stable
//      ids can have one word, and the peer would enter the wrong branch.
//   6. In a keyed choice, each label branch is its label step, with no
//      wrapper and no binder above it.  The endpoint enters a keyed
//      branch past its label step, so nothing may stand above that step.
//      The label step of a branch that starts with a binder is also the
//      entry of the loop, where it is a choice of its own.
//   7. Each label key of a choice has a stable identity
//      (foundation/reflect/Hash.h), so it has a label word.  A closure
//      type, an unnamed class and a class with internal linkage print a
//      name that is not a function of the type.  Two such keys can print
//      one name and share a word, so a choice that names one is not
//      well-formed, and the check reads no word.  A keyed step outside a
//      choice reads its word when it moves its message, and label_word_of
//      refuses such a key there with Label_Key_Without_Identity, which
//      names this rule.
//   8. A label can declare its wire number with the annotation
//      stable_number of foundation/reflect/StableNumber.h, on the label of the key
//      (the member type `label` of the key, or the key itself).  The word
//      is then the number with the top bit set, so a rename of the label
//      keeps it.  In a keyed choice, either each label declares a number
//      or none does, no two labels declare one number, and a number is
//      below 2^63 and stands one time on its label.
//   9. Retired<Number, P> retires a number of the choice or the keyed step
//      P: no label of P declares it, because a peer of an older version
//      still reads the number as the label that it named.  P declares the
//      number of each of its labels, and a chain of Retired retires no
//      number two times.
//
// A keyed step is a choice with one branch.  In the papers a message is
// a choice with one label, p⊕q:m(B) and p&q:m(B) (Barwell, Hou, Yoshida
// and Zhou, LMCS 2025, Definition 4.9), so a keyed step and a keyed
// choice of one branch are one type.  A step whose payload names a label
// key, anywhere but as a branch of a choice, is read as the keyed choice
// of its registration with the step as its one branch.  The type graph
// below reads it so, and the relation pairs it with a choice by label.
// The endpoint sends its label word, as a choice sends the word of the
// branch it picks.  An input step takes the note that the payload rule
// names.  A step whose payload names no label is a plain step.
//
// ── Recursion ─────────────────────────────────────────────────────────
//
// Recursion is iso-recursive.  A back node with no name binds the nearest
// binder above it, and a named back node binds the nearest binder of its
// name, which can stand above an inner binder.  The fold never folds a body
// back into its binder.  The
// refinement walk follows a back node to its binder and then into the
// body, which is an unfold, and it never does the inverse (Ekici,
// Kamegai and Yoshida, ITP 2025, Remark 17).  A protocol is well-formed
// only when each back node is guarded: some step or choice lies between
// it and its binder.  Without that guard the unfold does not stop.
//
// ── Named states ──────────────────────────────────────────────────────
//
// A named state stands for the member type `protocol` of a class, its name.
// The node of a named state has that protocol as its next node, so each walk
// that follows the next node sees through the name.  A protocol that reaches
// one state from many places names the state one time.  Its spelled type,
// its display text and the debug name of each type that names it then grow
// with the protocol, and not with the tree of its paths.
//
// The protocol of a name is closed: each back node in it binds a binder in
// it, so a name means one protocol at each place.  No name reaches itself.
// A cycle of names would be a recursion, and recursion is a binder with its
// back nodes.  first_named_cycle below finds such a cycle.
//
// An algebra that builds a type gives a named state for a named state.  The
// name of that state is folded_name below, and its protocol is the fold of
// the algebra over the protocol of the first name.  A fold that keeps the
// protocol keeps the name.  So the dual, the composition and the erasure of
// a protocol with named states keep the names, and the dual of the dual of
// a named state is that state.
//
// ── Versions ──────────────────────────────────────────────────────────
//
// A wrapper that declares versions (Versioned of fixy/session/Protocol.h)
// holds the oldest and the current version that its protocol speaks.  Each
// label states the first version that has it and the first that no longer
// has it (label_since and label_until of fixy/session/LabelWord.h).  The
// protocol of version V keeps each branch whose label V has, and drops the
// wrapper (at_version_of below).  So a peer that speaks an older version
// runs the protocol of that version, and a newer peer runs the same one.
// The rules, which first_version_fault below checks:
//   1. The wrapper stands at the root, and the oldest version is not after
//      the current one.
//   2. Below it, each choice with a label branch is keyed, and each label
//      of a choice or of a keyed step declares a wire number, so no rename
//      and no new place of a branch changes a word between two versions.
//   3. A label declares label_since and label_until one time at most, its
//      label_until is after its label_since, and its label_since is not
//      after the current version.
//   4. In each version, each choice keeps a label branch, and a keyed step
//      outside a choice is in each version, because a version cannot drop a
//      step from a sequence.
//
// ── No entry point for a specialization ───────────────────────────────
//
// The fold recurses in place.  It asks no template of a layer for the
// answer at a child, so no specialization of a template of the layer
// changes an answer at any depth.  The registry alone decides what a
// node is, and a seal closes the registry.
//
// Complexity: a translation unit reads the view of each type once, and
// each fold computes its result for each distinct (type, algebra,
// context) once.  So a fold is linear in the distinct subtrees of the
// protocol, and a subtree that two protocols share costs one read in the
// second.

#include <fixy/session/LabelWord.h>
#include <fixy/session/Registry.h>

#include <foundation/core/BuildText.h>
#include <foundation/core/Text.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/ConstevalList.h>
#include <foundation/reflect/ConstevalText.h>
#include <foundation/reflect/Hash.h>
#include <foundation/reflect/Refusal.h>
#include <foundation/reflect/StableNumber.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace fixy::session::transition {

// ── One node ──────────────────────────────────────────────────────────

// The branches live in static storage, so a node is a structural type,
// and decompose keeps one node for each type.
struct node {
    std::meta::info type{};
    bool is_registered = false;
    bool is_malformed = false;
    combinator entry{};
    std::meta::info payload{};
    std::meta::info next{};
    std::meta::info annotation{};
    // The role that the note of a choice names, or null for a choice with
    // no note and for each other kind.
    std::meta::info note_role{};
    std::meta::info value{};
    // The class of a named state, or null.
    std::meta::info name{};
    // The name of a named binder or of a named back node, or null for a
    // binder and a back node with no name and for each other kind.
    std::meta::info binder_name{};
    static_run<std::meta::info> branches{};
};

// The role that a note names: its one template argument, with its aliases
// removed.  A type that is no specialization with one type argument names no
// role, and the answer is null.  The node of a choice reads the note through
// this function, and so does a walk that reads the note that a payload rule
// names (input_note of fixy/session/Registry.h).
[[nodiscard]] consteval std::meta::info role_of_note(std::meta::info note) {
    const std::meta::info type = std::meta::dealias(note);
    if (!std::meta::is_type(type) || !std::meta::has_template_arguments(type)) return {};
    const static_run<std::meta::info> arguments = template_arguments_run(type);
    if (arguments.size() != 1 || !std::meta::is_type(arguments[0])) return {};
    return std::meta::dealias(arguments[0]);
}

namespace detail {

// True for the name of a named binder: a class type.  A name is compared by
// its reflection, so any class names a binder, and a protocol compares two
// binders by their position (the section on recursion).
[[nodiscard]] consteval bool is_binder_name(std::meta::info name) {
    return std::meta::is_type(name) && std::meta::is_class_type(std::meta::dealias(name));
}

}  // namespace detail

// A list of the names of the named binders above a node, as one type, so a
// fold context that holds it stays a structural value.  The list is in the
// order of the binders, the outermost first.
template <class... Names>
struct binder_names {};

inline constexpr std::meta::info no_binder_names = ^^binder_names<>;

// True when the list holds the name.  Complexity: linear in the list.
[[nodiscard]] consteval bool holds_binder_name(std::meta::info names, std::meta::info name) {
    for (const std::meta::info held : template_arguments_run(names)) {
        if (std::meta::dealias(held) == name) return true;
    }
    return false;
}

// The list with one more name after its last.  Complexity: linear in the
// list.
[[nodiscard]] consteval std::meta::info with_binder_name(std::meta::info names, std::meta::info name) {
    stack<std::meta::info> arguments{};
    for (const std::meta::info held : template_arguments_run(names))
        push(arguments, held);
    push(arguments, name);
    return std::meta::substitute(^^binder_names, arguments);
}

// The binders above a node, for a walk that asks whether a back node has its
// binder: whether a binder of any name stands above, and the names of the
// named binders above.
struct binder_scope {
    bool has_binder = false;
    std::meta::info names = no_binder_names;
};

// The scope below a binder: a binder stands above, and a named binder adds
// its name.
[[nodiscard]] consteval binder_scope scope_below(binder_scope scope, std::meta::info binder_name) {
    return binder_scope{true,
                        binder_name == std::meta::info{} ? scope.names : with_binder_name(scope.names, binder_name)};
}

// True when a binder of the scope binds the back node: the nearest binder for
// a back node with no name, and a binder of its name for a named one.
[[nodiscard]] consteval bool scope_binds(binder_scope scope, std::meta::info back_name) {
    if (back_name == std::meta::info{}) return scope.has_binder;
    return holds_binder_name(scope.names, back_name);
}

namespace detail {

template <class Name>
using name_protocol_t = typename Name::protocol;

// The member type `protocol` of the class `name`, with its aliases removed,
// or null.  A class that has no such member type, or that the unit only
// declares, has none.
[[nodiscard]] consteval std::meta::info protocol_of_name(std::meta::info name) {
    if (!std::meta::is_type(name) || !std::meta::is_class_type(std::meta::dealias(name))) return {};
    if (!std::meta::can_substitute(^^name_protocol_t, {std::meta::dealias(name)})) return {};
    return std::meta::dealias(std::meta::substitute(^^name_protocol_t, {std::meta::dealias(name)}));
}

// The template arguments of the type, or no element for a type that is no
// specialization.  Complexity: linear in the arguments.
[[nodiscard]] consteval ::foundation::reflect::ConstevalList<std::meta::info> arguments_or_none(std::meta::info type) {
    if (!std::meta::has_template_arguments(type)) return {};
    return ::foundation::reflect::read_template_arguments(type);
}

// The registered view of one type, read now.  `type` is a dealiased
// type.  decompose below keeps the answer for each type.
[[nodiscard]] consteval node decompose_now(std::meta::info registry, std::meta::info type) {
    node result{};
    result.type = type;
    const combinator_lookup lookup = lookup_combinator(registry, shape_of(result.type));
    if (!lookup.is_found) return result;
    result.entry = lookup.entry;
    result.is_registered = true;
    const bool has_arguments = std::meta::has_template_arguments(result.type);
    const ::foundation::reflect::ConstevalList<std::meta::info> arguments = arguments_or_none(result.type);
    const std::meta::info* const argument = arguments.begin();
    const std::size_t count = arguments.size();
    switch (result.entry.kind) {
        case shape_kind::terminal:
            result.is_malformed = has_arguments;
            break;
        // A back node has no argument, or the class of the name of its
        // binder.
        case shape_kind::back:
            if (has_arguments) {
                result.is_malformed = count != 1 || !detail::is_binder_name(argument[0]);
                if (!result.is_malformed) result.binder_name = std::meta::dealias(argument[0]);
            }
            break;
        case shape_kind::step:
            result.is_malformed = count != 2 || !std::meta::is_type(argument[0]) || !std::meta::is_type(argument[1]);
            if (!result.is_malformed) {
                result.payload = std::meta::dealias(argument[0]);
                result.next = std::meta::dealias(argument[1]);
            }
            break;
        // A binder holds its body, or the class of its name and its body.
        case shape_kind::binder:
            if (count == 2) {
                result.is_malformed = !detail::is_binder_name(argument[0]) || !std::meta::is_type(argument[1]);
                if (!result.is_malformed) {
                    result.binder_name = std::meta::dealias(argument[0]);
                    result.next = std::meta::dealias(argument[1]);
                }
                break;
            }
            result.is_malformed = count != 1 || !std::meta::is_type(argument[0]);
            if (!result.is_malformed) result.next = std::meta::dealias(argument[0]);
            break;
        case shape_kind::marker:
            result.is_malformed = count != 1 || !std::meta::is_type(argument[0]);
            if (!result.is_malformed) result.next = std::meta::dealias(argument[0]);
            break;
        case shape_kind::wrapper:
            result.is_malformed = count != 2 || std::meta::is_type(argument[0]) || !std::meta::is_type(argument[1]);
            if (!result.is_malformed) {
                result.value = argument[0];
                result.next = std::meta::dealias(argument[1]);
            }
            break;
        // A name that is a registered combinator, such as a VendorPinned
        // with its member protocol, would hide the combinator.  A name that
        // a walk meets before its definition has no protocol, and the answer
        // holds for the unit.
        case shape_kind::named: {
            result.is_malformed = count != 1 || !std::meta::is_type(argument[0])
                               || lookup_combinator(registry, shape_of(argument[0])).is_found;
            const std::meta::info protocol = result.is_malformed ? std::meta::info{} : protocol_of_name(argument[0]);
            result.is_malformed = result.is_malformed || protocol == std::meta::info{};
            if (!result.is_malformed) {
                result.name = std::meta::dealias(argument[0]);
                result.next = protocol;
            }
            break;
        }
        case shape_kind::choice: {
            std::size_t first = 0;
            // A note names one role.  A note with any other layout makes the
            // node malformed, so no walk reads a note that names no role.
            if (count != 0 && result.entry.annotation != std::meta::info{} && std::meta::is_type(argument[0])
                && shape_of(argument[0]) == result.entry.annotation) {
                result.annotation = std::meta::dealias(argument[0]);
                result.note_role = role_of_note(result.annotation);
                result.is_malformed = result.note_role == std::meta::info{};
                first = 1;
            }
            stack<std::meta::info> branches{};
            make_room(branches, count - first);
            std::meta::info* const branch = branches.items;
            std::size_t made = 0;
            for (std::size_t index = first; index < count; ++index) {
                if (!std::meta::is_type(argument[index])) {
                    result.is_malformed = true;
                    break;
                }
                branch[made++] = std::meta::dealias(argument[index]);
            }
            result.branches = to_static_run(static_run<std::meta::info>{branch, made});
            break;
        }
        default:
            result.is_malformed = true;
            break;
    }
    if (result.is_malformed) result.is_registered = false;
    return result;
}

}  // namespace detail

// The registered view of one type, read once per translation unit.
template <std::meta::info Registry, std::meta::info Type>
inline constexpr node node_v = detail::decompose_now(Registry, Type);

// The registered view of one type.  A type whose shape has no
// registration, or whose arguments do not match the layout of its kind,
// is not registered.  The view of a type is read once per translation
// unit, so each walk that meets a type again, in the same protocol or in
// another one, reads the kept view.  Complexity: linear in the number of
// arguments at the first read of a type.
[[nodiscard]] consteval node decompose(std::meta::info registry, std::meta::info type) {
    const std::meta::info dealiased = std::meta::dealias(type);
    if (!std::meta::is_type(dealiased)) {
        node result{};
        result.type = dealiased;
        return result;
    }
    return std::meta::extract<node>(std::meta::substitute(
        ^^node_v, {std::meta::reflect_constant(registry), std::meta::reflect_constant(dealiased)}));
}

[[nodiscard]] consteval bool is_registered(std::meta::info registry, std::meta::info type) {
    return decompose(registry, type).is_registered;
}

// The protocol of a named state, or null for each other type, read once per
// translation unit.  A walk that resolves many names reads this reflection
// and not the whole node.
template <std::meta::info Registry, std::meta::info Type>
inline constexpr std::meta::info named_protocol_v =
    node_v<Registry, Type>.entry.kind == shape_kind::named ? node_v<Registry, Type>.next : std::meta::info{};

[[nodiscard]] consteval std::meta::info protocol_under_name(std::meta::info registry, std::meta::info type) {
    const std::meta::info dealiased = std::meta::dealias(type);
    if (!std::meta::is_type(dealiased)) return {};
    return std::meta::extract<std::meta::info>(std::meta::substitute(
        ^^named_protocol_v, {std::meta::reflect_constant(registry), std::meta::reflect_constant(dealiased)}));
}

// ── The members of a node ─────────────────────────────────────────────
//
// The fold reads a node from its template arguments.  A reader of a layer
// can read a nested member of the node instead, such as `next`, and an
// explicit specialization of a combinator can give that member a value
// that the arguments do not give.  A member claim states the value that
// the arguments give to one member: a type for an alias member, or a
// reflected constant for a static data member.  members_agree checks each
// claim and the direct bases of the node.  A specialization that agrees
// with each claim is harmless, and it passes.
//
// A layer states its claims in one node reader: a function that is not a
// template, so no program can specialize a claim away.  The reader also
// names the children of the node that a reader of the layer can step to,
// and first_disagreeing_node walks them.

// The name of the member is a string literal.
struct member_claim {
    char const* name = "";
    std::meta::info value{};
};

// The claims, the direct bases and the children that a node reader gives
// for one node.  Each list is a stack, so a reader changes no vector.  A
// stack has no copy, so a reader fills the node_members of its caller.
struct node_members {
    bool is_node = false;
    stack<member_claim> claims{};
    stack<std::meta::info> bases{};
    stack<std::meta::info> children{};
};

using node_reader = void (*)(std::meta::info, node_members&);

// What a member list says about one claim.  `holds`: the first member with
// the identifier of the claim has the claimed value.  `differs`: that member
// has a different value.  `unlisted`: no member has the identifier.
enum class claim_reading : std::uint8_t {
    holds,
    differs,
    unlisted,
};

// The reading of `claim` in the `count` members at `members`.  A member has
// the claimed value when it is an alias of the claimed type, or a static
// data member with the claimed constant.  An inherited member is not a
// member here.  The list comes from a walk that sees private members, so
// the reflection of a member stays in this function and in members_agree.
[[nodiscard]] consteval claim_reading read_claim(const std::meta::info* members, std::size_t count,
                                                 const member_claim& claim) {
    for (std::size_t place = 0; place < count; ++place) {
        const std::meta::info member = members[place];
        if (!std::meta::has_identifier(member) || !::foundation::reflect::is_named(member, claim.name)) continue;
        const bool is_claimed_value =
            std::meta::is_type(claim.value)
                ? std::meta::is_type_alias(member) && std::meta::dealias(member) == std::meta::dealias(claim.value)
                : std::meta::is_variable(member) && std::meta::constant_of(member) == claim.value;
        return is_claimed_value ? claim_reading::holds : claim_reading::differs;
    }
    return claim_reading::unlisted;
}

// ── A member behind a closure ─────────────────────────────────────────
//
// The members_of of GCC 16 lists no alias member whose target is a closure
// type.  So a claim on such a member reads `unlisted`, and a node with a
// closure argument, such as a keyed message with a closure label or a step
// with a closure payload, would disagree with its own arguments.  The node
// is then read through a copy: the same template, with a stand-in in place
// of each argument that is the closure.  The copy lists the member, and the
// claims of the node hold on the copy at the stand-in.
//
// The copy and the node must come from one definition, at one source
// location.  An explicit specialization for the closure has its own
// location, so it cannot hide a member that disagrees behind the closure.
// A claim whose value holds the closure inside another type does not hold on
// the copy, so such a node stays refused.

[[nodiscard]] consteval bool members_agree(std::meta::info type, const node_members& view);

namespace detail {

// The argument of a copy in place of a closure.
struct closure_stand_in {};

// The place of the definition of a class: its file, line and column.
struct definition_place {
    const char* file = "";
    std::uint_least32_t line = 0;
    std::uint_least32_t column = 0;
};

[[nodiscard]] consteval definition_place place_of(std::meta::info type) {
    return {std::meta::source_location_of(type).file_name(), std::meta::source_location_of(type).line(),
            std::meta::source_location_of(type).column()};
}

// True when the two classes come from one definition: the same file, line
// and column.
[[nodiscard]] consteval bool is_same_definition(std::meta::info left, std::meta::info right) {
    const definition_place left_place = place_of(left);
    const definition_place right_place = place_of(right);
    if (left_place.line != right_place.line || left_place.column != right_place.column) return false;
    const char* left_file = left_place.file;
    const char* right_file = right_place.file;
    for (; *left_file != '\0' && *left_file == *right_file; ++left_file, ++right_file) {}
    return *left_file == *right_file;
}

// The member answer of `type` when its claim on `closure` reads unlisted.
// The copy is `type` with closure_stand_in in place of each template
// argument that is `closure`.  No copy exists when no argument is
// `closure`, when `closure` is the stand-in, or when the template refuses
// the copied arguments.  Each copy has one argument fewer that is not the
// stand-in, so a chain of copies ends.  The members of the copy must agree
// with the claims and the bases of `view`, each with the stand-in in place
// of the closure.  Complexity: one member walk of the copy, and one more
// copy for each other closure argument.
[[nodiscard]] consteval bool agrees_behind_closure(std::meta::info type, const node_members& view,
                                                   std::meta::info closure) {
    if (closure == ^^closure_stand_in || !std::meta::has_template_arguments(type)) return false;
    const static_run<std::meta::info> argument = template_arguments_run(type);
    const std::size_t argument_count = argument.size();
    stack<std::meta::info> copied_arguments{};
    bool is_replaced = false;
    for (std::size_t place = 0; place < argument_count; ++place) {
        const bool is_closure = std::meta::is_type(argument[place]) && std::meta::dealias(argument[place]) == closure;
        push(copied_arguments, is_closure ? ^^closure_stand_in : argument[place]);
        is_replaced = is_replaced || is_closure;
    }
    const std::meta::info shape = std::meta::template_of(type);
    if (!is_replaced || !std::meta::can_substitute(shape, copied_arguments)) return false;
    const std::meta::info copy = std::meta::substitute(shape, copied_arguments);
    if (!is_same_definition(type, copy)) return false;
    // size_of completes the copy, so that members_agree reads its members.
    if (std::meta::size_of(copy) == 0 || !std::meta::is_complete_type(copy)) return false;
    node_members copied{};
    copied.is_node = view.is_node;
    for (std::size_t place = 0; place < view.claims.top; ++place) {
        const member_claim& claim = view.claims.items[place];
        const bool is_closure = std::meta::is_type(claim.value) && std::meta::dealias(claim.value) == closure;
        push(copied.claims, member_claim{claim.name, is_closure ? ^^closure_stand_in : claim.value});
    }
    for (std::size_t place = 0; place < view.bases.top; ++place) {
        const std::meta::info base = view.bases.items[place];
        push(copied.bases, std::meta::dealias(base) == closure ? ^^closure_stand_in : base);
    }
    return members_agree(copy, copied);
}

}  // namespace detail

// True when each member that a claim of `view` names exists in `type` with
// the claimed value, and the direct bases of `type` are exactly the bases
// of `view`, in order.  A type that is only declared in this translation
// unit has no member that a reader can read, so it agrees.  A claim on a
// member that the list does not show is read behind a closure, as the
// section above states.  The walk reads the members of `type` one time for
// all the claims.  Complexity: linear in the members of `type` for each
// claim.
[[nodiscard]] consteval bool members_agree(std::meta::info type, const node_members& view) {
    if (!std::meta::is_complete_type(type)) return true;
    const std::size_t claim_count = view.claims.top;
    if (claim_count != 0) {
        const ::foundation::reflect::ConstevalList<std::meta::info> members =
            ::foundation::reflect::read_members(type, std::meta::access_context::unchecked());
        const std::meta::info* const member_list = members.begin();
        const std::size_t member_count = members.size();
        const member_claim* const claim = view.claims.items;
        for (std::size_t place = 0; place < claim_count; ++place) {
            const claim_reading reading = read_claim(member_list, member_count, claim[place]);
            if (reading == claim_reading::unlisted && std::meta::is_type(claim[place].value)) {
                return detail::agrees_behind_closure(type, view, std::meta::dealias(claim[place].value));
            }
            if (reading != claim_reading::holds) return false;
        }
    }
    const ::foundation::reflect::ConstevalList<std::meta::info> actual =
        ::foundation::reflect::read_bases(type, std::meta::access_context::unchecked());
    const std::size_t base_count = view.bases.top;
    if (actual.size() != base_count) return false;
    const std::meta::info* const base = actual.begin();
    const std::meta::info* const expected = view.bases.items;
    for (std::size_t index = 0; index < base_count; ++index) {
        if (std::meta::dealias(std::meta::type_of(base[index])) != std::meta::dealias(expected[index])) return false;
    }
    return true;
}

// The first node of `type`, in the order of a depth-first walk over the
// children that `read` names, whose members or bases disagree with its
// arguments, or the null reflection.  A type that `read` does not know is
// no node, so the walk stops there.  Complexity: linear in the nodes,
// times their members.
[[nodiscard]] consteval std::meta::info first_disagreeing_node(node_reader read, std::meta::info type) {
    const std::meta::info node_type = std::meta::dealias(type);
    node_members view{};
    read(node_type, view);
    if (!view.is_node) return {};
    if (!members_agree(node_type, view)) return node_type;
    for (std::size_t place = 0; place < view.children.top; ++place) {
        const std::meta::info below = first_disagreeing_node(read, view.children.items[place]);
        if (below != std::meta::info{}) return below;
    }
    return {};
}

// The message of a node whose members disagree with its arguments.
[[nodiscard]] consteval ::foundation::reflect::ConstevalText disagreeing_message(::foundation::core::TextView prefix,
                                                                                 std::meta::info type) {
    ::foundation::reflect::ConstevalText text;
    ::foundation::core::append_text(text, prefix);
    text.append("the node ");
    text.append_display_string(type);
    text.append(" has a nested member or a base that its template arguments do not give.  An explicit "
                "specialization of a combinator must keep each member that a reader reads, or a handle would "
                "step to a protocol that the fold never checked.");
    return text;
}

// The type under every registered wrapper and every named state at the head
// of `type`.  A cycle of names at the head has no type under it, so the walk
// stops at the loop limit of a constant evaluation.  The gates refuse each
// cycle of names first (first_named_cycle below).
[[nodiscard]] consteval std::meta::info strip_wrappers(std::meta::info registry, std::meta::info type) {
    std::meta::info current = std::meta::dealias(type);
    for (;;) {
        const node view = decompose(registry, current);
        if (!view.is_registered || (view.entry.kind != shape_kind::wrapper && view.entry.kind != shape_kind::named)) {
            return current;
        }
        current = view.next;
    }
}

// The shape at the head of `type` under its wrappers and named states.  A recognizer
// compares this with one shape, so it answers false for a type that is
// not a protocol and needs no registration of that type.
[[nodiscard]] consteval std::meta::info head_shape(std::meta::info registry, std::meta::info type) {
    return shape_of(strip_wrappers(registry, type));
}

// The first node of the spine of `type` that has no registration, in
// the order a depth-first walk reaches it, or the null reflection.
// Payloads, values and notes are not nodes.  Complexity: linear.
[[nodiscard]] consteval std::meta::info first_unregistered(std::meta::info registry, std::meta::info type) {
    const node view = decompose(registry, type);
    if (!view.is_registered) return view.type;
    if (view.next != std::meta::info{}) {
        const std::meta::info below = first_unregistered(registry, view.next);
        if (below != std::meta::info{}) return below;
    }
    for (const std::meta::info branch : view.branches) {
        const std::meta::info below = first_unregistered(registry, branch);
        if (below != std::meta::info{}) return below;
    }
    return {};
}

// The first incoherent registration on the spine of `type`, or none.
[[nodiscard]] consteval coherence_verdict first_incoherent(std::meta::info registry, std::meta::info type) {
    const node view = decompose(registry, type);
    if (!view.is_registered) return {};
    const coherence_verdict own = check_combinator(registry, view.entry.shape);
    if (own.reason != incoherence::none) return own;
    if (view.next != std::meta::info{}) {
        const coherence_verdict below = first_incoherent(registry, view.next);
        if (below.reason != incoherence::none) return below;
    }
    for (const std::meta::info branch : view.branches) {
        const coherence_verdict below = first_incoherent(registry, branch);
        if (below.reason != incoherence::none) return below;
    }
    return {};
}

// The text of a refusal for one type.  The refusal door of
// foundation/reflect/ConstevalText.h takes it, and a static assertion in a
// layer passes it through build_message of foundation/core/BuildText.h, so
// the build names the type it refused.
[[nodiscard]] consteval ::foundation::reflect::ConstevalText unregistered_message(::foundation::core::TextView prefix,
                                                                                  std::meta::info type) {
    ::foundation::reflect::ConstevalText text;
    ::foundation::core::append_text(text, prefix);
    text.append("the combinator ");
    text.append_display_string(type);
    text.append(" has no registration in the transition registry, or its template arguments do not match the "
                "layout of its kind.  Register it next to its declaration.  A combinator the fold does not know "
                "is refused, never passed.");
    return text;
}

[[nodiscard]] consteval ::foundation::reflect::ConstevalText incoherent_message(::foundation::core::TextView prefix,
                                                                                coherence_verdict verdict) {
    ::foundation::reflect::ConstevalText text;
    ::foundation::core::append_text(text, prefix);
    text.append("the registration of ");
    if (verdict.shape == std::meta::info{}) {
        text.append("a combinator");
    } else {
        text.append_display_string(verdict.shape);
    }
    text.append(" is incoherent: ");
    ::foundation::core::append_text(text, incoherence_name(verdict.reason));
    text.append('.');
    return text;
}

// ── The fold ──────────────────────────────────────────────────────────
//
// An algebra is a class with these members:
//
//   using result = ...;      bool or std::meta::info
//   using context = ...;     the state passed down to a child
//   result terminal(node, context, child)
//   result back(node, context, child)
//   result step(node, context, child)
//   result choice(node, context, child)
//   result binder(node, context, child)
//   result wrapper(node, context, child)
//   result marker(node, context, child)
//   result named(node, context, child)
//   result unregistered(node, context)
//
// An algebra has one member for each kind, and the fold calls the member
// of the kind of the node.  An algebra that lacks the member of a kind
// does not compile, so a kind that an algebra does not handle is refused
// and never passed.  `child(type, context)` gives the result for one
// child.  An algebra asks only for the children it needs, so a refusal
// stops the walk.
//
// The algebra and its context are structural types, and the result of an
// algebra depends only on the node, the algebra and the context.  So the
// fold keeps one result for each (type, algebra, context) in a
// translation unit, and a subtree that occurs again, in the same protocol
// or in another one, costs one read.  An algebra keeps its context small
// for this reason: a context that counts without a bound gives a new
// result for each count.

template <class Algebra>
[[nodiscard]] consteval typename Algebra::result fold(std::meta::info registry, std::meta::info type,
                                                      const Algebra& algebra, typename Algebra::context context);

namespace detail {

// The fold at one node, read now.  `type` is dealiased.
template <class Algebra>
[[nodiscard]] consteval typename Algebra::result fold_now(std::meta::info registry, std::meta::info type,
                                                          const Algebra& algebra, typename Algebra::context context) {
    const node view = decompose(registry, type);
    if (!view.is_registered) return algebra.unregistered(view, context);
    const auto child = [&](std::meta::info child_type, typename Algebra::context child_context) {
        return fold(registry, child_type, algebra, child_context);
    };
    switch (view.entry.kind) {
        case shape_kind::terminal:
            return algebra.terminal(view, context, child);
        case shape_kind::back:
            return algebra.back(view, context, child);
        case shape_kind::step:
            return algebra.step(view, context, child);
        case shape_kind::choice:
            return algebra.choice(view, context, child);
        case shape_kind::binder:
            return algebra.binder(view, context, child);
        case shape_kind::wrapper:
            return algebra.wrapper(view, context, child);
        case shape_kind::marker:
            return algebra.marker(view, context, child);
        case shape_kind::named:
            return algebra.named(view, context, child);
        default:
            break;
    }
    return algebra.unregistered(view, context);
}

}  // namespace detail

// The result of the fold at one node, read once per translation unit.
template <std::meta::info Registry, std::meta::info Type, auto Algebra, auto Context>
inline constexpr typename std::remove_cvref_t<decltype(Algebra)>::result fold_v =
    detail::fold_now(Registry, Type, Algebra, Context);

template <class Algebra>
[[nodiscard]] consteval typename Algebra::result fold(std::meta::info registry, std::meta::info type,
                                                      const Algebra& algebra, typename Algebra::context context) {
    return std::meta::extract<typename Algebra::result>(std::meta::substitute(
        ^^fold_v, {std::meta::reflect_constant(registry), std::meta::reflect_constant(std::meta::dealias(type)),
                   std::meta::reflect_constant(algebra), std::meta::reflect_constant(context)}));
}

// ── The names that an algebra makes ───────────────────────────────────

// The name of the named state that the algebra Algebra, with the context
// Context, makes of the named state of Source.  Its protocol is the fold of
// the algebra over the protocol of Source, which the build reads one time,
// when a walk first meets the state.
template <std::meta::info Registry, auto Algebra, auto Context, class Source>
struct folded_name {
    using protocol = typename[:fold(Registry, detail::protocol_of_name(^^Source), Algebra, Context):];
};

namespace detail {

// The named state that an algebra makes of the named state `view`, of the
// shape `shape`, when the fold of its protocol is `body`.  A fold that keeps
// the protocol keeps the name.  A body that is null stays null, so the
// splice of the result stops the build.
template <class Algebra>
[[nodiscard]] consteval std::meta::info fold_named(std::meta::info registry, const node& view, std::meta::info shape,
                                                   std::meta::info body, const Algebra& algebra,
                                                   typename Algebra::context context) {
    if (body == std::meta::info{}) return {};
    if (body == view.next) return std::meta::substitute(shape, {view.name});
    return std::meta::substitute(
        shape, {std::meta::substitute(^^folded_name,
                                      {std::meta::reflect_constant(registry), std::meta::reflect_constant(algebra),
                                       std::meta::reflect_constant(context), view.name})});
}

// The first name when `name` is the name that the algebra made of it with
// the context, or null.
template <class Algebra>
[[nodiscard]] consteval std::meta::info folded_source(std::meta::info registry, std::meta::info name,
                                                      const Algebra& algebra, typename Algebra::context context) {
    if (!std::meta::has_template_arguments(name) || std::meta::template_of(name) != ^^folded_name) return {};
    const static_run<std::meta::info> argument = template_arguments_run(name);
    if (argument[0] != std::meta::reflect_constant(registry) || argument[1] != std::meta::reflect_constant(algebra)
        || argument[2] != std::meta::reflect_constant(context)) {
        return {};
    }
    return std::meta::dealias(argument[3]);
}

}  // namespace detail

// ── Algebras ──────────────────────────────────────────────────────────

// The bit that every label word carries and no position carries.
inline constexpr std::uint64_t label_word_bit = std::uint64_t{1} << 63;

namespace detail {

template <class Key>
using key_label_t = typename Key::label;

// The type that names the label of a key: the member type `label` of the
// key, as PeerMsg and Labelled give it, or the key itself.
[[nodiscard]] consteval std::meta::info label_name_of(std::meta::info key) {
    const std::meta::info bare = std::meta::dealias(key);
    if (std::meta::is_class_type(bare) && std::meta::can_substitute(^^key_label_t, {bare}))
        return std::meta::dealias(std::meta::substitute(^^key_label_t, {bare}));
    return bare;
}

}  // namespace detail

// The stable_number annotations of the label of a key (rule 8 of the section
// on branches and labels).  Complexity: linear in the annotations of the
// label.
[[nodiscard]] consteval ::foundation::reflect::declared_stable_number declared_label_number_of(std::meta::info key) {
    return ::foundation::reflect::declared_stable_number_of(detail::label_name_of(key));
}

// The wire word of a label key.  A label that declares a number has the
// number with the top bit set as its word (rule 8 of the section on
// branches and labels).  Each other key has its stable type id with the
// top bit set.  That word reads the name of the label, so only a protocol
// that stays in one process, whose two ends run one build, reaches it: the
// rules of versions refuse a label with no number in a versioned protocol,
// and a carrier that leaves its process takes only a versioned protocol
// (Wire_Label_Without_Number of fixy/session/Entry.h).  A key with no
// stable identity has no word, by rule 7.  The
// choice check refuses such a key, and a number that is not valid, before
// it reads a word.  A keyed step outside a choice reads its word here, so
// the evaluation that asks stops with a refusal that names the rule.
// Complexity: linear in the length of the printed name of the key.
[[nodiscard]] consteval std::uint64_t label_word_of(std::meta::info key) {
    const std::meta::info label = std::meta::dealias(key);
    const ::foundation::reflect::declared_stable_number declared = declared_label_number_of(label);
    if (declared.count != 0) {
        if (!::foundation::reflect::is_valid_stable_number(declared)) {
            ::foundation::reflect::refuse_at_compile_time(
                u8"fixy::session::diagnostic [Label_Number_Not_Valid]: the label of a keyed step declares a number "
                u8"that is 2^63 or more, or declares two numbers (rule 8 of the section on branches and labels, "
                u8"fixy/session/Fold.h).  Give the label one stable_number below 2^63.",
                label);
        }
        return declared.value | label_word_bit;
    }
    if (!::foundation::reflect::has_stable_identity(label)) {
        // The context of the diagnostic names the step and its key.
        ::foundation::reflect::refuse_at_compile_time(
            u8"fixy::session::diagnostic [Label_Key_Without_Identity]: a label key of a keyed step has no stable "
            u8"identity, so it has no label word (rule 7 of the section on branches and labels, fixy/session/Fold.h).  "
            u8"A closure type, an unnamed class and a class with internal linkage print a name that is not a "
            u8"function of the type.  Give the label a declared name in a named namespace.",
            label);
    }
    const std::uint64_t id = ::foundation::reflect::stable_type_id(label);
    return id | label_word_bit;
}

// The head of one branch of a choice, under its wrappers and named states.
// `payload` is the payload of a head step, or null.  `label_key` is the
// label that the payload names through its registration, or null.
// `has_stable_key` is false when that key has no stable identity, and
// `label_word` is the word of a key with one, or zero.  `is_at_root` is
// false when a wrapper, a named state or a binder stands above the head
// step.
struct branch_head {
    bool is_label = true;
    std::meta::info payload{};
    std::meta::info label_key{};
    bool has_stable_key = true;
    std::uint64_t label_word = 0;
    bool is_at_root = true;
    // The label of the key declares a number, and the number is valid
    // (rule 8 of the section on branches and labels).
    bool has_declared_number = false;
    bool is_number_valid = true;
};

// Why a choice is not well-formed, by the rules of the section on
// branches and labels.
enum class choice_fault : std::uint8_t {
    none,
    no_label_branch,
    label_after_non_label,
    non_label_in_output,
    repeated_non_label_payload,
    repeated_label_key,
    mixed_label_keys,
    label_word_collision,
    keyed_label_below_root,
    label_key_without_identity,
    mixed_label_numbers,
    label_number_not_valid,
    repeated_label_number,
    retired_label_number,
    retired_number_repeated,
    retired_without_numbered_labels,
};

namespace detail {

// A branch is a label unless its head, under wrappers, named states and
// binders, is an input step whose payload a payload registration marks as no
// label.  A binder at the head is looked through, because its first action
// is the first action of its body.  `root` is a dealiased type, and
// head_of_branch below keeps the answer for each type.  Complexity: linear
// in the wrappers, named states and binders at the head.
[[nodiscard]] consteval branch_head head_of_branch_now(std::meta::info registry, std::meta::info root) {
    branch_head result{};
    node head = decompose(registry, strip_wrappers(registry, root));
    while (head.is_registered && head.entry.kind == shape_kind::binder) {
        head = decompose(registry, strip_wrappers(registry, head.next));
    }
    result.is_at_root = head.type == root;
    if (!head.is_registered || head.entry.kind != shape_kind::step) return result;
    result.payload = head.payload;
    const payload_lookup rule = lookup_payload_rule(registry, head.payload);
    if (!rule.is_found) return result;
    result.is_label = head.entry.direction != polarity::input || rule.entry.is_label;
    if (rule.entry.label_key != std::meta::info{} && std::meta::can_substitute(rule.entry.label_key, {head.payload})) {
        result.label_key = std::meta::dealias(std::meta::substitute(rule.entry.label_key, {head.payload}));
        result.has_stable_key = ::foundation::reflect::has_stable_identity(result.label_key);
        const ::foundation::reflect::declared_stable_number declared = declared_label_number_of(result.label_key);
        result.has_declared_number = declared.count != 0;
        result.is_number_valid = !result.has_declared_number || ::foundation::reflect::is_valid_stable_number(declared);
        if (result.has_stable_key && result.is_number_valid) result.label_word = label_word_of(result.label_key);
    }
    return result;
}

}  // namespace detail

// The head of one branch, read once per translation unit.
template <std::meta::info Registry, std::meta::info Branch>
inline constexpr branch_head branch_head_v = detail::head_of_branch_now(Registry, Branch);

namespace detail {

[[nodiscard]] consteval branch_head head_of_branch(std::meta::info registry, std::meta::info branch) {
    return std::meta::extract<branch_head>(
        std::meta::substitute(^^branch_head_v, {std::meta::reflect_constant(registry),
                                                std::meta::reflect_constant(std::meta::dealias(branch))}));
}

[[nodiscard]] consteval bool is_label_branch(std::meta::info registry, std::meta::info branch) {
    return head_of_branch(registry, branch).is_label;
}

// The label key of a step whose payload names one, or null.  Complexity:
// one read of the payload rules.
[[nodiscard]] consteval std::meta::info step_label_key(std::meta::info registry, const node& step) {
    if (!step.is_registered || step.entry.kind != shape_kind::step) return {};
    const payload_lookup rule = lookup_payload_rule(registry, step.payload);
    if (!rule.is_found || rule.entry.label_key == std::meta::info{}) return {};
    if (step.entry.direction == polarity::input && !rule.entry.is_label) return {};
    if (!std::meta::can_substitute(rule.entry.label_key, {step.payload})) return {};
    return std::meta::dealias(std::meta::substitute(rule.entry.label_key, {step.payload}));
}

[[nodiscard]] consteval std::size_t label_count(std::meta::info registry, const node& choice) {
    std::size_t count = 0;
    for (const std::meta::info branch : choice.branches) {
        if (is_label_branch(registry, branch)) ++count;
    }
    return count;
}

}  // namespace detail

// The first rule of the section on branches and labels that the choice
// breaks, or none.  Complexity: O(b²) for b branches, from the pairwise
// uniqueness rule.
[[nodiscard]] consteval choice_fault fault_of_choice(std::meta::info registry, const node& choice) {
    const std::size_t count = choice.branches.size();
    stack<branch_head> head_storage{};
    for (std::size_t place = 0; place < count; ++place)
        push(head_storage, detail::head_of_branch(registry, choice.branches.data[place]));
    const branch_head* const heads = head_storage.items;
    bool has_label = false;
    bool non_label_seen = false;
    for (std::size_t place = 0; place < count; ++place) {
        if (heads[place].is_label) {
            has_label = true;
            if (non_label_seen) return choice_fault::label_after_non_label;
        } else {
            if (choice.entry.direction == polarity::output) return choice_fault::non_label_in_output;
            non_label_seen = true;
        }
    }
    if (!has_label) return choice_fault::no_label_branch;
    std::size_t keyed = 0;
    std::size_t labels = 0;
    for (std::size_t place = 0; place < count; ++place) {
        if (!heads[place].is_label) continue;
        ++labels;
        if (heads[place].label_key != std::meta::info{}) ++keyed;
    }
    if (keyed != 0 && keyed != labels) return choice_fault::mixed_label_keys;
    std::size_t numbered = 0;
    for (std::size_t place = 0; place < count; ++place) {
        if (heads[place].is_label && heads[place].has_declared_number) ++numbered;
    }
    if (numbered != 0 && numbered != keyed) return choice_fault::mixed_label_numbers;
    for (std::size_t place = 0; place < count; ++place) {
        if (keyed != 0 && heads[place].is_label && !heads[place].is_at_root) {
            return choice_fault::keyed_label_below_root;
        }
        if (heads[place].is_label && !heads[place].has_stable_key) return choice_fault::label_key_without_identity;
        if (heads[place].is_label && !heads[place].is_number_valid) return choice_fault::label_number_not_valid;
    }
    for (std::size_t first = 0; first < count; ++first) {
        for (std::size_t second = first + 1; second < count; ++second) {
            const branch_head& left = heads[first];
            const branch_head& right = heads[second];
            if (!left.is_label && !right.is_label && left.payload == right.payload) {
                return choice_fault::repeated_non_label_payload;
            }
            if (left.is_label && right.is_label && left.label_key != std::meta::info{}
                && left.label_key == right.label_key) {
                return choice_fault::repeated_label_key;
            }
            if (left.is_label && right.is_label && left.has_declared_number && right.has_declared_number
                && left.label_word == right.label_word) {
                return choice_fault::repeated_label_number;
            }
            if (left.is_label && right.is_label && left.label_key != std::meta::info{}
                && left.label_word == right.label_word) {
                return choice_fault::label_word_collision;
            }
        }
    }
    return choice_fault::none;
}

[[nodiscard]] consteval ::foundation::core::TextView choice_fault_name(choice_fault fault) {
    switch (fault) {
        case choice_fault::none:
            return "none";
        case choice_fault::no_label_branch:
            return "the choice has no label branch, so no endpoint can pick a branch or send a label";
        case choice_fault::label_after_non_label:
            return "a label branch follows a branch that is no label, so its wire label is not its position";
        case choice_fault::non_label_in_output:
            return "an internal choice holds a branch that is no label, which no endpoint can pick";
        case choice_fault::repeated_non_label_payload:
            return "two branches that are no label receive the same payload, so the event that enters one is "
                   "ambiguous";
        case choice_fault::repeated_label_key:
            return "two label branches name the same label";
        case choice_fault::mixed_label_keys:
            return "some label branches name a label key and some do not, so the choice has no single kind of wire "
                   "word";
        case choice_fault::label_word_collision:
            return "two label keys of the choice have one label word, so the peer cannot tell the two labels apart";
        case choice_fault::keyed_label_below_root:
            return "a label branch of a keyed choice starts with a wrapper or a binder, or a named state, not with "
                   "its label step.  The endpoint enters the branch past the label word of that step, so a wrapper, a "
                   "name or a loop entry above the step has no place on the wire.  A name can stand after the label "
                   "step";
        case choice_fault::label_key_without_identity:
            return "a label key of the choice has no stable identity, so it has no label word.  A closure type, an "
                   "unnamed class and a class with internal linkage print a name that is not a function of the "
                   "type.  Give the label a declared name in a named namespace";
        case choice_fault::mixed_label_numbers:
            return "some labels of the choice declare a wire number and some do not, so a rename of a label without "
                   "a number changes its word.  Give each label of the choice a stable_number";
        case choice_fault::label_number_not_valid:
            return "a label of the choice declares a number that is 2^63 or more, or declares two numbers.  Give "
                   "the label one stable_number below 2^63";
        case choice_fault::repeated_label_number:
            return "two labels of the choice declare one wire number, so the peer cannot tell the two labels apart";
        case choice_fault::retired_label_number:
            return "a label of the choice declares a number that a Retired above the choice retires.  A peer of an "
                   "older version reads that number as the label that it named, so give the label a new number";
        case choice_fault::retired_number_repeated:
            return "a chain of Retired retires one number two times";
        case choice_fault::retired_without_numbered_labels:
            return "a Retired stands above a node that is no keyed choice or keyed step whose labels each declare a "
                   "wire number, so the number that it retires names nothing";
        default:
            break;
    }
    return "an unknown fault";
}

// True when the node is a step whose payload names a label key.  Outside
// a choice such a step is a choice with one branch.
[[nodiscard]] consteval bool is_keyed_step(std::meta::info registry, const node& step) {
    return detail::step_label_key(registry, step) != std::meta::info{};
}

namespace detail {

// The first rule that the chain of Retired from `view` down breaks, or
// none (rule 9 of the section on branches and labels).  The chain retires
// each number one time, and the node below it is a keyed choice or a keyed
// step whose labels each declare a number that the chain does not retire.
// Complexity: the length of the chain times the labels below it.
[[nodiscard]] consteval choice_fault retired_fault_of(std::meta::info registry, const node& view) {
    stack<std::uint64_t> numbers{};
    node below = view;
    while (below.is_registered && below.entry.kind == shape_kind::wrapper && below.entry.retires_label) {
        const std::uint64_t number = std::meta::extract<std::uint64_t>(below.value);
        for (const std::uint64_t held : numbers) {
            if (held == number) return choice_fault::retired_number_repeated;
        }
        push(numbers, number);
        below = decompose(registry, below.next);
    }
    stack<branch_head> heads{};
    if (below.is_registered && below.entry.kind == shape_kind::choice) {
        for (const std::meta::info branch : below.branches)
            push(heads, head_of_branch(registry, branch));
    } else if (is_keyed_step(registry, below)) {
        push(heads, head_of_branch(registry, below.type));
    } else {
        return choice_fault::retired_without_numbered_labels;
    }
    bool has_label = false;
    for (const branch_head& head : heads) {
        if (!head.is_label) continue;
        has_label = true;
        if (!head.has_declared_number || !head.is_number_valid) return choice_fault::retired_without_numbered_labels;
        const std::uint64_t number = head.label_word & ~label_word_bit;
        for (const std::uint64_t held : numbers) {
            if (held == number) return choice_fault::retired_label_number;
        }
    }
    return has_label ? choice_fault::none : choice_fault::retired_without_numbered_labels;
}

}  // namespace detail

struct choice_verdict {
    choice_fault fault = choice_fault::none;
    std::meta::info choice{};
};

// The first choice on the spine of `type` that breaks a rule of the
// section on branches and labels, or a verdict with no fault.
// Complexity: the sum of O(b²) over the choices of the spine.
[[nodiscard]] consteval choice_verdict first_faulty_choice(std::meta::info registry, std::meta::info type) {
    const node view = decompose(registry, type);
    if (!view.is_registered) return {};
    if (view.entry.kind == shape_kind::choice) {
        const choice_fault own = fault_of_choice(registry, view);
        if (own != choice_fault::none) return {own, view.type};
    }
    if (view.entry.kind == shape_kind::wrapper && view.entry.retires_label) {
        const choice_fault own = detail::retired_fault_of(registry, view);
        if (own != choice_fault::none) return {own, view.type};
    }
    if (view.next != std::meta::info{}) {
        const choice_verdict below = first_faulty_choice(registry, view.next);
        if (below.fault != choice_fault::none) return below;
    }
    for (const std::meta::info branch : view.branches) {
        const choice_verdict below = first_faulty_choice(registry, branch);
        if (below.fault != choice_fault::none) return below;
    }
    return {};
}

namespace detail {

[[nodiscard]] consteval bool value_is_admitted(const node& wrapper) {
    if (wrapper.entry.value_admits == std::meta::info{}) return true;
    if (!std::meta::can_substitute(wrapper.entry.value_admits, {wrapper.value})) return false;
    return std::meta::extract<bool>(std::meta::substitute(wrapper.entry.value_admits, {wrapper.value}));
}

// Puts the branches of a choice after a mapping on `arguments`, with the
// note first when the target shape carries a note of the same template.
consteval void push_choice_arguments(std::meta::info registry, const node& choice, std::meta::info target_shape,
                                     const stack<std::meta::info>& mapped, stack<std::meta::info>& arguments) {
    const combinator_lookup target = lookup_combinator(registry, target_shape);
    if (choice.annotation != std::meta::info{} && target.is_found
        && target.entry.annotation == choice.entry.annotation) {
        push(arguments, choice.annotation);
    }
    for (const std::meta::info branch : mapped)
        push(arguments, branch);
}

// The choice of `target_shape` over the mapped branches of `choice`.
[[nodiscard]] consteval std::meta::info rebuild_choice(std::meta::info registry, const node& choice,
                                                       std::meta::info target_shape,
                                                       const stack<std::meta::info>& mapped) {
    stack<std::meta::info> arguments{};
    push_choice_arguments(registry, choice, target_shape, mapped, arguments);
    return std::meta::substitute(target_shape, arguments);
}

// A call stops the constant evaluation, and the diagnostic names it.
void a_rebuild_over_one_child_reads_a_node_with_no_child() noexcept;

// The node `view` of `target_shape` over the mapped child `below`: a step
// keeps its payload, a wrapper keeps its value, and a binder and a marker
// hold the child alone.  A terminal, a back node, a choice and a named
// state have no such form, so a call on one stops the build.
[[nodiscard]] consteval std::meta::info rebuild_over(const node& view, std::meta::info target_shape,
                                                     std::meta::info below) {
    switch (view.entry.kind) {
        case shape_kind::step:
            return std::meta::substitute(target_shape, {view.payload, below});
        case shape_kind::wrapper:
            return std::meta::substitute(target_shape, {view.value, below});
        case shape_kind::binder:
            if (view.binder_name != std::meta::info{})
                return std::meta::substitute(target_shape, {view.binder_name, below});
            return std::meta::substitute(target_shape, {below});
        case shape_kind::marker:
            return std::meta::substitute(target_shape, {below});
        case shape_kind::terminal:
        case shape_kind::back:
        case shape_kind::choice:
        case shape_kind::named:
        default:
            break;
    }
    a_rebuild_over_one_child_reads_a_node_with_no_child();
    return {};
}

// rebuild_over for a fold whose null result is a refusal: a null child
// gives the null reflection, so the refusal goes up to the root.
[[nodiscard]] consteval std::meta::info rebuild_over_unless_null(const node& view, std::meta::info target_shape,
                                                                 std::meta::info below) {
    if (below == std::meta::info{}) return {};
    return rebuild_over(view, target_shape, below);
}

}  // namespace detail

// True for a node where a protocol may stop: a terminal, under any
// wrappers.  A marker is a place on the spine, not a stop.
struct terminal_algebra {
    using result = bool;
    using context = int;

    template <class Child>
    consteval bool terminal(const node&, context, const Child&) const {
        return true;
    }
    template <class Child>
    consteval bool back(const node&, context, const Child&) const {
        return false;
    }
    template <class Child>
    consteval bool step(const node&, context, const Child&) const {
        return false;
    }
    template <class Child>
    consteval bool choice(const node&, context, const Child&) const {
        return false;
    }
    template <class Child>
    consteval bool binder(const node&, context, const Child&) const {
        return false;
    }
    template <class Child>
    consteval bool wrapper(const node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval bool marker(const node&, context, const Child&) const {
        return false;
    }
    template <class Child>
    consteval bool named(const node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    consteval bool unregistered(const node&, context) const { return false; }
};

// True when a choice somewhere on the spine has no label branch.  A
// handle at such a choice is stuck: an empty internal choice has no
// branch to pick, and an empty external choice has no label the peer
// can send.  A payload that is a protocol becomes a session of its own,
// where an empty choice leaves its holder stuck, so the walk looks into
// it too.
struct empty_choice_algebra {
    using result = bool;
    using context = int;
    std::meta::info registry{};

    template <class Child>
    consteval bool terminal(const node&, context, const Child&) const {
        return false;
    }
    template <class Child>
    consteval bool back(const node&, context, const Child&) const {
        return false;
    }
    template <class Child>
    consteval bool step(const node& view, context ctx, const Child& child) const {
        if (view.entry.payload_is_protocol && child(view.payload, ctx)) return true;
        return child(view.next, ctx);
    }
    template <class Child>
    consteval bool choice(const node& view, context ctx, const Child& child) const {
        if (detail::label_count(registry, view) == 0) return true;
        for (const std::meta::info branch : view.branches) {
            if (child(branch, ctx)) return true;
        }
        return false;
    }
    template <class Child>
    consteval bool binder(const node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval bool wrapper(const node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval bool marker(const node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval bool named(const node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    consteval bool unregistered(const node&, context) const { return true; }
};

// Well-formedness:
//
//   1. Each back node has a binder above it, and a step or a choice
//      lies between the two (the guard).
//   2. No binder body is a terminal.  A loop over a terminal never
//      reaches its back node.
//   3. No output step sends a payload that a payload registration
//      marks as not sendable.
//   4. Each wrapper value is admitted by the value filter.
//   5. Each choice obeys the seven rules of the section on branches and
//      labels.
//   6. Each step whose payload names a label has a keyed choice in its
//      registration, so the step reads as that choice.
//   7. Each combinator is plain.  A combinator that no plain protocol
//      holds is refused at every depth.
//   8. A payload that is a protocol is well-formed outside every binder.
//      The endpoint travels to another participant, so a back node of it
//      cannot name a binder of the carrier.
//   9. The protocol of a named state is well-formed outside every binder.
//      A name means one protocol at each place where it stands, so a back
//      node of it cannot name a binder above the name.
//
// Rules 1 and 2 for a named binder and its back node:
//
//   1. A named back node has a binder of its name above it, and a step or a
//      choice lies between the two.
//   2. No binder of a name stands inside a binder of the same name.  The
//      inner binder would hide the outer one, and a named back node exists
//      to reach the outer one.
//
// A back node with no name binds the nearest binder, so its rule asks only
// whether a binder stands above it.  A named back node binds the nearest
// binder of its name, so the position also holds the names of the binders
// above the node, and the names that no step or choice has guarded since
// their binder.  Two lists of names keep the position a structural value.

// The first rule of recursion that a node breaks, or none.
enum class recursion_fault : std::uint8_t {
    none,
    back_has_no_binder,
    back_not_guarded,
    binder_name_shadowed,
    binder_body_terminal
};

// The code of a fault, which a diagnostic puts between brackets.
[[nodiscard]] consteval ::foundation::core::TextView recursion_fault_code(recursion_fault fault) {
    switch (fault) {
        case recursion_fault::none:
            return "None";
        case recursion_fault::back_has_no_binder:
            return "Var_Has_No_Binder";
        case recursion_fault::back_not_guarded:
            return "Var_Not_Guarded";
        case recursion_fault::binder_name_shadowed:
            return "Rec_Name_Shadowed";
        case recursion_fault::binder_body_terminal:
            return "Loop_Body_Terminal";
        default:
            break;
    }
    return "Recursion_Fault_Unknown";
}

// The rule that a fault breaks, for a diagnostic.
[[nodiscard]] consteval ::foundation::core::TextView recursion_fault_text(recursion_fault fault) {
    switch (fault) {
        case recursion_fault::none:
            return "no rule";
        case recursion_fault::back_has_no_binder:
            return "a back node has no binder above it that binds it";
        case recursion_fault::back_not_guarded:
            return "no step or choice lies between a back node and its binder";
        case recursion_fault::binder_name_shadowed:
            return "a named binder stands inside a binder of the same name, which it would hide";
        case recursion_fault::binder_body_terminal:
            return "the body of a binder is a terminal, so the loop never reaches its back node";
        default:
            break;
    }
    return "an unknown rule of recursion";
}

struct well_formed_algebra {
    struct position {
        bool is_in_binder = false;
        bool is_guarded = true;
        // The names of the named binders above the node.
        std::meta::info names = no_binder_names;
        // The names of the named binders above the node that no step or
        // choice has guarded since the binder.
        std::meta::info unguarded = no_binder_names;
    };
    using result = bool;
    using context = position;
    std::meta::info registry{};

    // The position after a step or a choice: each binder above is guarded.
    static consteval position guarded(position ctx) { return position{ctx.is_in_binder, true, ctx.names}; }

    // The fault of a back node at the position, or none.
    static consteval recursion_fault fault_of_back(const node& view, position ctx) {
        if (view.binder_name == std::meta::info{}) {
            if (!ctx.is_in_binder) return recursion_fault::back_has_no_binder;
            return ctx.is_guarded ? recursion_fault::none : recursion_fault::back_not_guarded;
        }
        if (!holds_binder_name(ctx.names, view.binder_name)) return recursion_fault::back_has_no_binder;
        return holds_binder_name(ctx.unguarded, view.binder_name) ? recursion_fault::back_not_guarded
                                                                  : recursion_fault::none;
    }

    // The fault of a binder at the position, or none.
    consteval recursion_fault fault_of_binder(const node& view, position ctx) const {
        if (fold(registry, view.next, terminal_algebra{}, 0)) return recursion_fault::binder_body_terminal;
        if (view.binder_name != std::meta::info{} && holds_binder_name(ctx.names, view.binder_name))
            return recursion_fault::binder_name_shadowed;
        return recursion_fault::none;
    }

    // The position of the body of a binder.
    static consteval position below_binder(const node& view, position ctx) {
        if (view.binder_name == std::meta::info{}) return position{true, false, ctx.names, ctx.unguarded};
        return position{true, false, with_binder_name(ctx.names, view.binder_name),
                        with_binder_name(ctx.unguarded, view.binder_name)};
    }

    template <class Child>
    consteval bool terminal(const node& view, context, const Child&) const {
        return view.entry.is_plain;
    }
    template <class Child>
    consteval bool back(const node& view, context ctx, const Child&) const {
        return view.entry.is_plain && fault_of_back(view, ctx) == recursion_fault::none;
    }
    template <class Child>
    consteval bool step(const node& view, context ctx, const Child& child) const {
        if (!view.entry.is_plain) return false;
        if (view.entry.direction == polarity::output) {
            const payload_lookup rule = lookup_payload_rule(registry, view.payload);
            if (rule.is_found && !rule.entry.is_sendable) return false;
        }
        if (is_keyed_step(registry, view) && view.entry.keyed_choice == std::meta::info{}) return false;
        if (view.entry.payload_is_protocol && !child(view.payload, position{})) return false;
        return child(view.next, guarded(ctx));
    }
    template <class Child>
    consteval bool choice(const node& view, context ctx, const Child& child) const {
        if (!view.entry.is_plain) return false;
        if (fault_of_choice(registry, view) != choice_fault::none) return false;
        for (const std::meta::info branch : view.branches) {
            if (!child(branch, guarded(ctx))) return false;
        }
        return true;
    }
    template <class Child>
    consteval bool binder(const node& view, context ctx, const Child& child) const {
        if (!view.entry.is_plain) return false;
        if (fault_of_binder(view, ctx) != recursion_fault::none) return false;
        return child(view.next, below_binder(view, ctx));
    }
    template <class Child>
    consteval bool wrapper(const node& view, context ctx, const Child& child) const {
        if (view.entry.retires_label && detail::retired_fault_of(registry, view) != choice_fault::none) return false;
        // The versions of a protocol stand at its root, which the caller of
        // the fold reads (rule 1 of the section on versions).
        if (view.entry.declares_versions) return false;
        return view.entry.is_plain && detail::value_is_admitted(view) && child(view.next, ctx);
    }
    // A marker carries no message, so it is no guard.
    template <class Child>
    consteval bool marker(const node& view, context ctx, const Child& child) const {
        return view.entry.is_plain && child(view.next, ctx);
    }
    template <class Child>
    consteval bool named(const node& view, context, const Child& child) const {
        return view.entry.is_plain && child(view.next, position{false, true});
    }
    consteval bool unregistered(const node&, context) const { return false; }
};

// The first node of a protocol that breaks a rule of recursion, and the rule,
// or none.
struct recursion_verdict {
    recursion_fault fault = recursion_fault::none;
    std::meta::info node_type{};
};

namespace detail {

[[nodiscard]] consteval recursion_verdict first_recursion_fault_at(std::meta::info registry, std::meta::info type,
                                                                   well_formed_algebra::position ctx) {
    using position = well_formed_algebra::position;
    const node view = decompose(registry, type);
    if (!view.is_registered) return {};
    const well_formed_algebra rules{registry};
    switch (view.entry.kind) {
        case shape_kind::back: {
            const recursion_fault fault = well_formed_algebra::fault_of_back(view, ctx);
            return fault == recursion_fault::none ? recursion_verdict{} : recursion_verdict{fault, view.type};
        }
        case shape_kind::binder: {
            const recursion_fault fault = rules.fault_of_binder(view, ctx);
            if (fault != recursion_fault::none) return {fault, view.type};
            return first_recursion_fault_at(registry, view.next, well_formed_algebra::below_binder(view, ctx));
        }
        case shape_kind::step: {
            if (view.entry.payload_is_protocol) {
                const recursion_verdict carried = first_recursion_fault_at(registry, view.payload, position{});
                if (carried.fault != recursion_fault::none) return carried;
            }
            return first_recursion_fault_at(registry, view.next, well_formed_algebra::guarded(ctx));
        }
        case shape_kind::choice:
            for (const std::meta::info branch : view.branches) {
                const recursion_verdict below =
                    first_recursion_fault_at(registry, branch, well_formed_algebra::guarded(ctx));
                if (below.fault != recursion_fault::none) return below;
            }
            return {};
        case shape_kind::wrapper:
        case shape_kind::marker:
            return first_recursion_fault_at(registry, view.next, ctx);
        case shape_kind::named:
            return first_recursion_fault_at(registry, view.next, position{});
        case shape_kind::terminal:
        default:
            break;
    }
    return {};
}

}  // namespace detail

// The first node of `type` that breaks a rule of recursion, read outside
// every binder, or none.  The diagnostics of the layer name the node and the
// rule.  Complexity: linear in the size of the protocol, with no cache: the
// walk runs only for a refused protocol.
[[nodiscard]] consteval recursion_verdict first_recursion_fault(std::meta::info registry, std::meta::info type) {
    return detail::first_recursion_fault_at(registry, std::meta::dealias(type), well_formed_algebra::position{});
}

// The dual: each combinator becomes its registered dual, and each child
// becomes its dual.  A payload and a value do not change.
struct dual_algebra {
    using result = std::meta::info;
    using context = int;
    std::meta::info registry{};

    template <class Child>
    consteval std::meta::info terminal(const node& view, context, const Child&) const {
        return rebuild_nullary(view);
    }
    template <class Child>
    consteval std::meta::info back(const node& view, context, const Child&) const {
        return rebuild_nullary(view);
    }
    template <class Child>
    consteval std::meta::info step(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.dual, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info choice(const node& view, context ctx, const Child& child) const {
        stack<std::meta::info> mapped{};
        for (const std::meta::info branch : view.branches)
            push(mapped, child(branch, ctx));
        return detail::rebuild_choice(registry, view, view.entry.dual, mapped);
    }
    template <class Child>
    consteval std::meta::info binder(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.dual, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info wrapper(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.dual, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info marker(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.dual, child(view.next, ctx));
    }
    // The dual of a name that the dual made is its first name, so the dual
    // of the dual of a named state is that state.
    template <class Child>
    consteval std::meta::info named(const node& view, context ctx, const Child& child) const {
        const std::meta::info source = detail::folded_source(registry, view.name, *this, ctx);
        if (source != std::meta::info{}) return std::meta::substitute(view.entry.dual, {source});
        return detail::fold_named(registry, view, view.entry.dual, child(view.next, ctx), *this, ctx);
    }
    consteval std::meta::info unregistered(const node&, context) const { return {}; }

private:
    // A named back node keeps its name in its dual.
    static consteval std::meta::info rebuild_nullary(const node& view) {
        if (view.entry.dual == std::meta::info{}) return view.type;
        if (view.binder_name != std::meta::info{}) return std::meta::substitute(view.entry.dual, {view.binder_name});
        return view.entry.dual;
    }
};

// The note that a keyed step stands for as a choice: the note that its
// payload rule names for an input step, or null.
[[nodiscard]] consteval std::meta::info implied_note(std::meta::info registry, const node& step) {
    if (step.entry.direction != polarity::input) return {};
    const payload_lookup rule = lookup_payload_rule(registry, step.payload);
    if (!rule.is_found || rule.entry.input_note == std::meta::info{}) return {};
    if (!std::meta::can_substitute(rule.entry.input_note, {step.payload})) return {};
    return std::meta::dealias(std::meta::substitute(rule.entry.input_note, {step.payload}));
}

// The canonical spelling of a protocol.  A keyed step and the keyed
// choice of that one branch are one type, so the choice of one label
// branch, with no other branch and the note that the step stands for, is
// written as its step.  Every other node keeps its shape.  Two spellings
// of one protocol have one canonical spelling, so a test that compares
// types, such as duality, compares canonical spellings.  A node the
// registry does not know stays as it is.
struct canonical_algebra {
    using result = std::meta::info;
    using context = int;
    std::meta::info registry{};

    template <class Child>
    consteval std::meta::info terminal(const node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info back(const node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info step(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info choice(const node& view, context ctx, const Child& child) const {
        if (view.branches.size() == 1) {
            const node head = decompose(registry, view.branches[0]);
            if (is_keyed_step(registry, head) && head.entry.keyed_choice == view.entry.shape
                && implied_note(registry, head) == view.annotation) {
                return child(view.branches[0], ctx);
            }
        }
        stack<std::meta::info> mapped{};
        for (const std::meta::info branch : view.branches)
            push(mapped, child(branch, ctx));
        return detail::rebuild_choice(registry, view, view.entry.shape, mapped);
    }
    template <class Child>
    consteval std::meta::info binder(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info wrapper(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info marker(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info named(const node& view, context ctx, const Child& child) const {
        return detail::fold_named(registry, view, view.entry.shape, child(view.next, ctx), *this, ctx);
    }
    consteval std::meta::info unregistered(const node& view, context) const { return view.type; }
};

// The name of the named binder at a depth, counted from the root of the
// protocol: the first named binder on a path has the depth 0.
template <std::size_t Depth>
struct binder_level {};

// The spelling of a protocol with its binders read by position (the de Bruijn
// level of each binder).  Each named binder takes the name binder_level of its
// depth among the named binders above it, and each named back node the name
// of the level of its binder.  Two protocols that differ only in the names of
// their binders have one spelling, so a comparison and a digest that read it
// read each binder by position.  The spelling is itself well-formed when the
// protocol is: no two binders on one path have one depth.  The protocol of a
// named state is closed, so its binders count from its own root, and the
// state keeps its name.  A back node whose binder the walk does not hold, as
// in a protocol that is not well-formed, keeps its name.  The context is the
// list of the names of the named binders above the node.
struct binders_by_position_algebra {
    using result = std::meta::info;
    using context = std::meta::info;
    std::meta::info registry{};

    static consteval std::meta::info level_name(std::size_t depth) {
        return std::meta::substitute(^^binder_level, {std::meta::reflect_constant(depth)});
    }

    template <class Child>
    consteval std::meta::info terminal(const node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info back(const node& view, context names, const Child&) const {
        if (view.binder_name == std::meta::info{}) return view.type;
        std::size_t depth = 0;
        for (const std::meta::info held : template_arguments_run(names)) {
            if (std::meta::dealias(held) == view.binder_name)
                return std::meta::substitute(view.entry.shape, {level_name(depth)});
            ++depth;
        }
        return view.type;
    }
    // A payload that is a protocol is closed, so its binders count from its own
    // root.
    template <class Child>
    consteval std::meta::info step(const node& view, context names, const Child& child) const {
        if (view.entry.payload_is_protocol)
            return std::meta::substitute(view.entry.shape,
                                         {child(view.payload, no_binder_names), child(view.next, names)});
        return detail::rebuild_over(view, view.entry.shape, child(view.next, names));
    }
    template <class Child>
    consteval std::meta::info choice(const node& view, context names, const Child& child) const {
        stack<std::meta::info> mapped{};
        for (const std::meta::info branch : view.branches)
            push(mapped, child(branch, names));
        return detail::rebuild_choice(registry, view, view.entry.shape, mapped);
    }
    template <class Child>
    consteval std::meta::info binder(const node& view, context names, const Child& child) const {
        if (view.binder_name == std::meta::info{})
            return detail::rebuild_over(view, view.entry.shape, child(view.next, names));
        const std::meta::info body = child(view.next, with_binder_name(names, view.binder_name));
        return std::meta::substitute(view.entry.shape, {level_name(template_arguments_run(names).size()), body});
    }
    template <class Child>
    consteval std::meta::info wrapper(const node& view, context names, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, names));
    }
    template <class Child>
    consteval std::meta::info marker(const node& view, context names, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, names));
    }
    template <class Child>
    consteval std::meta::info named(const node& view, context, const Child&) const {
        return view.type;
    }
    consteval std::meta::info unregistered(const node& view, context) const { return view.type; }
};

// The spelling of `type` with its binders read by position.  Complexity: one
// fold, linear in the distinct nodes.
[[nodiscard]] consteval std::meta::info binders_by_position(std::meta::info registry, std::meta::info type) {
    return fold(registry, type, binders_by_position_algebra{registry}, no_binder_names);
}

// Sequential composition with a suffix: each terminal that does not
// absorb its suffix becomes the suffix.  A back node stays, because it
// marks a loop-back and not an end.
struct compose_algebra {
    using result = std::meta::info;
    using context = int;
    std::meta::info registry{};
    std::meta::info suffix{};

    template <class Child>
    consteval std::meta::info terminal(const node& view, context, const Child&) const {
        return view.entry.absorbs_suffix ? view.type : suffix;
    }
    template <class Child>
    consteval std::meta::info back(const node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info step(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info choice(const node& view, context ctx, const Child& child) const {
        stack<std::meta::info> mapped{};
        for (const std::meta::info branch : view.branches)
            push(mapped, child(branch, ctx));
        return detail::rebuild_choice(registry, view, view.entry.shape, mapped);
    }
    template <class Child>
    consteval std::meta::info binder(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info wrapper(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info marker(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info named(const node& view, context ctx, const Child& child) const {
        return detail::fold_named(registry, view, view.entry.shape, child(view.next, ctx), *this, ctx);
    }
    consteval std::meta::info unregistered(const node&, context) const { return {}; }
};

// Composition at one branch: the walk passes each step, binder, wrapper,
// marker and named state, and at the first choice it composes the suffix
// into branch `index` alone.  The layer refuses a spine that reaches a terminal or
// a back node first, and an index past the last branch.  The algebra
// answers the null reflection for both.
struct compose_at_choice_algebra {
    using result = std::meta::info;
    using context = int;
    std::meta::info registry{};
    std::size_t index = 0;
    std::meta::info suffix{};

    template <class Child>
    consteval std::meta::info terminal(const node&, context, const Child&) const {
        return {};
    }
    template <class Child>
    consteval std::meta::info back(const node&, context, const Child&) const {
        return {};
    }
    template <class Child>
    consteval std::meta::info step(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over_unless_null(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info choice(const node& view, context, const Child&) const {
        if (index >= view.branches.size()) return {};
        stack<std::meta::info> mapped{};
        for (std::size_t place = 0; place < view.branches.size(); ++place) {
            push(mapped, place == index ? fold(registry, view.branches[place], compose_algebra{registry, suffix}, 0)
                                        : view.branches[place]);
        }
        return detail::rebuild_choice(registry, view, view.entry.shape, mapped);
    }
    template <class Child>
    consteval std::meta::info binder(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over_unless_null(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info wrapper(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over_unless_null(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info marker(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over_unless_null(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info named(const node& view, context ctx, const Child& child) const {
        return detail::fold_named(registry, view, view.entry.shape, child(view.next, ctx), *this, ctx);
    }
    consteval std::meta::info unregistered(const node&, context) const { return {}; }
};

// The unfold of a binder: the fold of its body, where each back node that
// the binder binds becomes the binder, the replacement.  A back node with no
// name binds the nearest binder above it, so the fold keeps each binder of
// the body as it is, with its own back nodes, and the replacement captures no
// back node.  A named back node binds the nearest binder of its name, which
// can stand above an inner binder.  So the unfold of a named binder also
// enters each inner binder, where it replaces only the back nodes of its own
// name.  No binder stands inside a binder of its own name (the
// well-formedness), so the replacement captures no back node there either.
// A named state keeps its name, because its protocol is closed: each back
// node in it binds a binder in it.  A node that the registry does not know
// gives the null reflection, so the splice of the result stops the build.
struct unfold_algebra {
    // The context is 0 at the level of the body of the unfolded binder, and
    // 1 inside an inner binder.
    using result = std::meta::info;
    using context = int;
    std::meta::info registry{};
    std::meta::info replacement{};
    // The name of the unfolded binder, or null for a binder with no name.
    std::meta::info replacement_name{};
    // True when the unfold also replaces each back node with no name that the
    // binder binds.  The handle keeps those, because its loop context binds
    // them (named_unfold_of).
    bool replaces_unnamed = true;

    template <class Child>
    consteval std::meta::info terminal(const node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info back(const node& view, context ctx, const Child&) const {
        if (view.binder_name == std::meta::info{}) return ctx == 0 && replaces_unnamed ? replacement : view.type;
        return view.binder_name == replacement_name ? replacement : view.type;
    }
    template <class Child>
    consteval std::meta::info step(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over_unless_null(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info choice(const node& view, context ctx, const Child& child) const {
        stack<std::meta::info> mapped{};
        for (const std::meta::info branch : view.branches) {
            const std::meta::info below = child(branch, ctx);
            if (below == std::meta::info{}) return {};
            push(mapped, below);
        }
        return detail::rebuild_choice(registry, view, view.entry.shape, mapped);
    }
    // An inner binder of the same name binds its own back nodes of the name.
    // No author writes one (the well-formedness), but an unfolded position
    // holds a copy of the binder itself, as a Var that became its Rec.
    template <class Child>
    consteval std::meta::info binder(const node& view, context, const Child& child) const {
        if (replacement_name == std::meta::info{} || view.binder_name == replacement_name) return view.type;
        return detail::rebuild_over_unless_null(view, view.entry.shape, child(view.next, 1));
    }
    template <class Child>
    consteval std::meta::info wrapper(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over_unless_null(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info marker(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over_unless_null(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info named(const node& view, context, const Child&) const {
        return view.type;
    }
    consteval std::meta::info unregistered(const node&, context) const { return {}; }
};

// The unfold of a binder node: its body with each back node that it binds
// replaced by the node.  Any other node is its own unfold.  The fold keeps
// one answer for each node in a translation unit.
[[nodiscard]] consteval std::meta::info unfold_of(std::meta::info registry, std::meta::info type) {
    const node view = decompose(registry, type);
    if (!view.is_registered || view.entry.kind != shape_kind::binder) return std::meta::dealias(type);
    return fold(registry, view.next, unfold_algebra{registry, view.type, view.binder_name}, 0);
}

// The body of a named binder with each back node of its name replaced by the
// binder, and each back node with no name kept: the body that a handle enters
// at a Rec.  The loop context of the handle binds a Continue of the body, as
// for a Loop, so a Continue keeps the check of the permission set of each
// iteration.  A Var of the name becomes the Rec itself, and the handle enters
// the Rec again there.  A binder with no name gives its body as it is.
[[nodiscard]] consteval std::meta::info named_unfold_of(std::meta::info registry, std::meta::info type) {
    const node view = decompose(registry, type);
    if (!view.is_registered || view.entry.kind != shape_kind::binder) return std::meta::dealias(type);
    if (view.binder_name == std::meta::info{}) return view.next;
    return fold(registry, view.next, unfold_algebra{registry, view.type, view.binder_name, false}, 0);
}

namespace detail {

// True for a node that the walk to the first stop of a spine passes.
[[nodiscard]] consteval bool passes_to_first_stop(const node& view) {
    return view.is_registered
        && (view.entry.kind == shape_kind::step || view.entry.kind == shape_kind::binder
            || view.entry.kind == shape_kind::wrapper || view.entry.kind == shape_kind::marker
            || view.entry.kind == shape_kind::named);
}

}  // namespace detail

// The first node on the spine where composition at a branch stops: the
// first choice, terminal or back node under the steps, binders, wrappers,
// markers and named states at the head.
[[nodiscard]] consteval node first_stop_of_spine(std::meta::info registry, std::meta::info type) {
    node view = decompose(registry, type);
    while (detail::passes_to_first_stop(view))
        view = decompose(registry, view.next);
    return view;
}

// The number of binders on the spine above its first stop.
[[nodiscard]] consteval std::size_t binders_above_first_stop(std::meta::info registry, std::meta::info type) {
    std::size_t depth = 0;
    node view = decompose(registry, type);
    while (detail::passes_to_first_stop(view)) {
        if (view.entry.kind == shape_kind::binder) ++depth;
        view = decompose(registry, view.next);
    }
    return depth;
}

// ── Capture under composition ─────────────────────────────────────────
//
// A back node binds the nearest binder above it.  A suffix with a back
// node that no binder of the suffix binds is open: its loop-back names a
// binder of the context.  Composition puts the suffix where a terminal of
// the prefix stood.  When a binder of the prefix stands above that
// terminal, the open back node binds it, and the suffix loops in a loop
// that it never named.  This is the capture of a free variable under
// substitution.  With a bare back node as the suffix, every exit of a
// loop becomes a loop-back, and the protocol can never end.
//
// A composition without capture keeps terminability: when each node of
// the prefix and of the suffix can reach a terminal, each node of the
// result can too, because a replaced terminal leads into the suffix and
// every other path is unchanged.
//
// The probe reads no hook.  A node that the registry does not know can
// hide a binder or a back node, so the probe answers true at it, and a
// composition over such a node with an open suffix is refused.

// Finds a node by the binders above it.  `target` names what to find: a
// back node that no binder above it binds, or a terminal that composition
// replaces with a binder above it.  The context is the scope of the binders
// above the node (binder_scope).
struct binding_probe_algebra {
    enum class probe : std::uint8_t {
        open_back,
        bound_terminal
    };
    using result = bool;
    using context = binder_scope;
    probe target = probe::open_back;

    template <class Child>
    consteval bool terminal(const node& view, context scope, const Child&) const {
        return target == probe::bound_terminal && scope.has_binder && !view.entry.absorbs_suffix;
    }
    template <class Child>
    consteval bool back(const node& view, context scope, const Child&) const {
        return target == probe::open_back && !scope_binds(scope, view.binder_name);
    }
    template <class Child>
    consteval bool step(const node& view, context scope, const Child& child) const {
        return child(view.next, scope);
    }
    template <class Child>
    consteval bool choice(const node& view, context scope, const Child& child) const {
        for (const std::meta::info branch : view.branches) {
            if (child(branch, scope)) return true;
        }
        return false;
    }
    template <class Child>
    consteval bool binder(const node& view, context scope, const Child& child) const {
        return child(view.next, scope_below(scope, view.binder_name));
    }
    template <class Child>
    consteval bool wrapper(const node& view, context scope, const Child& child) const {
        return child(view.next, scope);
    }
    template <class Child>
    consteval bool marker(const node& view, context scope, const Child& child) const {
        return child(view.next, scope);
    }
    template <class Child>
    consteval bool named(const node& view, context scope, const Child& child) const {
        return child(view.next, scope);
    }
    consteval bool unregistered(const node&, context) const { return true; }
};

// True when `type` holds a back node that no binder of `type` binds.
// Complexity: linear in the size of the protocol.
[[nodiscard]] consteval bool has_open_back(std::meta::info registry, std::meta::info type) {
    return fold(registry, type, binding_probe_algebra{binding_probe_algebra::probe::open_back}, binder_scope{});
}

// True when composition replaces a terminal of `type` that stands below a
// binder, with `binders_above` binders counted above `type` itself.
// Complexity: linear in the size of the protocol.
[[nodiscard]] consteval bool has_bound_terminal(std::meta::info registry, std::meta::info type,
                                                std::size_t binders_above = 0) {
    return fold(registry, type, binding_probe_algebra{binding_probe_algebra::probe::bound_terminal},
                binder_scope{binders_above > 0, no_binder_names});
}

// ── Runs that an algebra joins ────────────────────────────────────────
//
// An algebra whose result is a set of items gives a run, and it joins the
// runs of its children in the order that it asks them.  The join keeps the
// first place of each item, so the result of a node lists each item one time,
// in the order of a walk that reads the children in that order.

// True when an item of the run equals `item`.  Complexity: linear in the run.
template <class T>
[[nodiscard]] consteval bool run_holds(static_run<T> run, const T& item) {
    for (const T& held : run) {
        if (held == item) return true;
    }
    return false;
}

// The items of `left`, then each item of `right` that `left` does not hold.
// Complexity: the product of the two lengths.
template <class T>
[[nodiscard]] consteval static_run<T> join_runs(static_run<T> left, static_run<T> right) {
    if (right.empty()) return left;
    if (left.empty()) return right;
    stack<T> joined{};
    for (const T& item : left)
        push(joined, item);
    for (const T& item : right) {
        if (!run_holds(left, item)) push(joined, item);
    }
    return joined.top == left.size() ? left : to_static_run(joined);
}

// The run of one item.
template <class T>
[[nodiscard]] consteval static_run<T> run_of_one(const T& item) {
    stack<T> own{};
    push(own, item);
    return to_static_run(own);
}

// ── Cycles of names ───────────────────────────────────────────────────

// The named states that a protocol reaches with no named state between: each
// named state on its spine and in each payload that is a protocol.  The fold
// stops at each named state, so it ends on a cycle of names too.
struct names_below_algebra {
    using result = static_run<std::meta::info>;
    using context = int;

    template <class Child>
    consteval result terminal(const node&, context, const Child&) const {
        return {};
    }
    template <class Child>
    consteval result back(const node&, context, const Child&) const {
        return {};
    }
    template <class Child>
    consteval result step(const node& view, context ctx, const Child& child) const {
        const result after = child(view.next, ctx);
        return view.entry.payload_is_protocol ? join_runs(child(view.payload, ctx), after) : after;
    }
    template <class Child>
    consteval result choice(const node& view, context ctx, const Child& child) const {
        result names{};
        for (const std::meta::info branch : view.branches)
            names = join_runs(names, child(branch, ctx));
        return names;
    }
    template <class Child>
    consteval result binder(const node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval result wrapper(const node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval result marker(const node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval result named(const node& view, context, const Child&) const {
        return run_of_one(view.type);
    }
    consteval result unregistered(const node&, context) const { return {}; }
};

namespace detail {

// The named state on a cycle of names that the walk from `named` finds, or
// null.  `open` holds the names on the path of the walk, and `closed` the
// names whose walk ended with no cycle.  Complexity: one visit for each
// name, times the scans of the two stacks.
consteval std::meta::info cycle_through(std::meta::info registry, std::meta::info named, stack<std::meta::info>& open,
                                        stack<std::meta::info>& closed) {
    for (const std::meta::info done : closed) {
        if (done == named) return {};
    }
    for (const std::meta::info on_path : open) {
        if (on_path == named) return named;
    }
    push(open, named);
    const node view = decompose(registry, named);
    if (view.next != std::meta::info{}) {
        for (const std::meta::info below : fold(registry, view.next, names_below_algebra{}, 0)) {
            const std::meta::info found = cycle_through(registry, below, open, closed);
            if (found != std::meta::info{}) return found;
        }
    }
    --open.top;
    push(closed, named);
    return {};
}

[[nodiscard]] consteval std::meta::info first_named_cycle_now(std::meta::info registry, std::meta::info type) {
    stack<std::meta::info> open{};
    stack<std::meta::info> closed{};
    for (const std::meta::info below : fold(registry, type, names_below_algebra{}, 0)) {
        const std::meta::info found = cycle_through(registry, below, open, closed);
        if (found != std::meta::info{}) return found;
    }
    return {};
}

}  // namespace detail

// The walk for one type, read once per translation unit.
template <std::meta::info Registry, std::meta::info Type>
inline constexpr std::meta::info named_cycle_v = detail::first_named_cycle_now(Registry, Type);

// A named state of `type` that reaches itself through the protocols of the
// names, or null.  A protocol with no named state costs one fold.
[[nodiscard]] consteval std::meta::info first_named_cycle(std::meta::info registry, std::meta::info type) {
    const std::meta::info dealiased = std::meta::dealias(type);
    if (!std::meta::is_type(dealiased) || fold(registry, dealiased, names_below_algebra{}, 0).empty()) return {};
    return std::meta::extract<std::meta::info>(std::meta::substitute(
        ^^named_cycle_v, {std::meta::reflect_constant(registry), std::meta::reflect_constant(dealiased)}));
}

// ── Versions ──────────────────────────────────────────────────────────

// The versions of a label: each version from `since` to the one before
// `until`.  A label with no annotation is in each version.  `is_valid` is
// false when the label declares an annotation two times, or when `until`
// is not after `since` (rule 3 of the section on versions).
struct label_span {
    std::uint32_t since = 0;
    std::uint32_t until = 0xFFFFFFFFU;
    bool is_valid = true;
};

// The span of the label of a key.  Complexity: linear in the annotations of
// the label.
[[nodiscard]] consteval label_span label_span_of(std::meta::info key) {
    const std::meta::info name = detail::label_name_of(key);
    const bool can_annotate = std::meta::is_class_type(name) || std::meta::is_enum_type(name);
    if (!can_annotate || !std::meta::is_complete_type(name)) return {};
    label_span span{};
    const ::foundation::reflect::TypedAnnotations since =
        ::foundation::reflect::typed_annotations_of(name, ^^::fixy::session::label_since);
    const ::foundation::reflect::TypedAnnotations until =
        ::foundation::reflect::typed_annotations_of(name, ^^::fixy::session::label_until);
    if (since.count != 0) span.since = std::meta::extract<::fixy::session::label_since>(since.first).value;
    if (until.count != 0) span.until = std::meta::extract<::fixy::session::label_until>(until.first).value;
    span.is_valid = since.count <= 1 && until.count <= 1 && span.until > span.since;
    return span;
}

[[nodiscard]] consteval bool is_in_version(label_span span, std::uint32_t version) {
    return span.since <= version && version < span.until;
}

// Why a protocol breaks a rule of the section on versions.
enum class version_fault : std::uint8_t {
    none,
    versioned_not_at_root,
    versions_out_of_order,
    positional_choice,
    label_without_number,
    label_span_not_valid,
    label_since_after_current,
    choice_empty_in_a_version,
    keyed_step_not_in_every_version,
};

[[nodiscard]] consteval ::foundation::core::TextView version_fault_code(version_fault fault) {
    switch (fault) {
        case version_fault::none:
            return "None";
        case version_fault::versioned_not_at_root:
            return "Versioned_Not_At_Root";
        case version_fault::versions_out_of_order:
            return "Versions_Out_Of_Order";
        case version_fault::positional_choice:
            return "Versioned_Positional_Choice";
        case version_fault::label_without_number:
            return "Versioned_Label_Without_Number";
        case version_fault::label_span_not_valid:
            return "Label_Span_Not_Valid";
        case version_fault::label_since_after_current:
            return "Label_Since_After_Current";
        case version_fault::choice_empty_in_a_version:
            return "Choice_Empty_In_A_Version";
        case version_fault::keyed_step_not_in_every_version:
            return "Keyed_Step_Not_In_Every_Version";
        default:
            break;
    }
    return "Version_Fault_Unknown";
}

[[nodiscard]] consteval ::foundation::core::TextView version_fault_text(version_fault fault) {
    switch (fault) {
        case version_fault::none:
            return "no rule";
        case version_fault::versioned_not_at_root:
            return "a Versioned stands below the root of the protocol, and the versions of a protocol stand at its "
                   "root";
        case version_fault::versions_out_of_order:
            return "the oldest version is after the current version";
        case version_fault::positional_choice:
            return "a choice of a versioned protocol sends the position of a branch, which a new place of the branch "
                   "changes.  Give each label of the choice a label key with a stable_number";
        case version_fault::label_without_number:
            return "a label of a versioned protocol declares no stable_number, so a rename of the label changes its "
                   "word between two versions";
        case version_fault::label_span_not_valid:
            return "a label declares label_since or label_until two times, or its label_until is not after its "
                   "label_since";
        case version_fault::label_since_after_current:
            return "a label declares a label_since after the current version of the protocol";
        case version_fault::choice_empty_in_a_version:
            return "a choice keeps no label branch in a version that the protocol speaks";
        case version_fault::keyed_step_not_in_every_version:
            return "the label of a keyed step outside a choice is not in each version that the protocol speaks, "
                   "and a version cannot drop a step from a sequence";
        default:
            break;
    }
    return "an unknown rule of versions";
}

// The first node of a protocol that breaks a rule of the section on
// versions, and the rule, or none.
struct version_verdict {
    version_fault fault = version_fault::none;
    std::meta::info node_type{};
};

namespace detail {

// The rules of the labels of one choice of a versioned protocol.
// Complexity: the labels times the count of the versions.
[[nodiscard]] consteval version_fault version_fault_of_choice(std::meta::info registry, const node& choice,
                                                              ::fixy::session::Versions versions) {
    stack<branch_head> heads{};
    stack<label_span> spans{};
    for (const std::meta::info branch : choice.branches) {
        const branch_head head = head_of_branch(registry, branch);
        if (!head.is_label) continue;
        if (head.label_key == std::meta::info{}) return version_fault::positional_choice;
        if (!head.has_declared_number) return version_fault::label_without_number;
        const label_span span = label_span_of(head.label_key);
        if (!span.is_valid) return version_fault::label_span_not_valid;
        if (span.since > versions.current) return version_fault::label_since_after_current;
        push(heads, head);
        push(spans, span);
    }
    if (heads.top == 0) return version_fault::none;
    // The caller holds oldest <= current, and the loop stops at current, so
    // it never steps past the largest version.
    for (std::uint32_t version = versions.oldest;; ++version) {
        bool is_kept = false;
        for (const label_span& span : spans)
            is_kept = is_kept || is_in_version(span, version);
        if (!is_kept) return version_fault::choice_empty_in_a_version;
        if (version == versions.current) break;
    }
    return version_fault::none;
}

// The rules of a keyed step outside a choice of a versioned protocol.
[[nodiscard]] consteval version_fault version_fault_of_keyed_step(std::meta::info registry, const node& step,
                                                                  ::fixy::session::Versions versions) {
    const std::meta::info key = step_label_key(registry, step);
    if (declared_label_number_of(key).count == 0) return version_fault::label_without_number;
    const label_span span = label_span_of(key);
    if (!span.is_valid) return version_fault::label_span_not_valid;
    if (span.since > versions.oldest || span.until <= versions.current) {
        return version_fault::keyed_step_not_in_every_version;
    }
    return version_fault::none;
}

// The first fault below the root.  `has_versions` is true below a Versioned
// at the root.  `is_branch_head` is true for a branch of a choice, whose label
// step the rules of the choice read (rule 6 of the section on branches and
// labels puts it at the root of the branch).  Complexity: linear in the size
// of the protocol, with the cost of each choice above.
[[nodiscard]] consteval version_verdict first_version_fault_at(std::meta::info registry, std::meta::info type,
                                                               bool has_versions, ::fixy::session::Versions versions,
                                                               bool is_branch_head) {
    const node view = decompose(registry, type);
    if (!view.is_registered) return {};
    if (view.entry.kind == shape_kind::wrapper && view.entry.declares_versions) {
        return {version_fault::versioned_not_at_root, view.type};
    }
    if (has_versions) {
        version_fault own = version_fault::none;
        if (view.entry.kind == shape_kind::choice) {
            own = version_fault_of_choice(registry, view, versions);
        } else if (!is_branch_head && is_keyed_step(registry, view)) {
            own = version_fault_of_keyed_step(registry, view, versions);
        }
        if (own != version_fault::none) return {own, view.type};
    }
    if (view.entry.payload_is_protocol) {
        const version_verdict carried = first_version_fault_at(registry, view.payload, false, versions, false);
        if (carried.fault != version_fault::none) return carried;
    }
    if (view.next != std::meta::info{}) {
        const version_verdict below = first_version_fault_at(registry, view.next, has_versions, versions, false);
        if (below.fault != version_fault::none) return below;
    }
    for (const std::meta::info branch : view.branches) {
        const version_verdict below = first_version_fault_at(registry, branch, has_versions, versions, true);
        if (below.fault != version_fault::none) return below;
    }
    return {};
}

}  // namespace detail

// True when the root of the protocol declares its versions.
[[nodiscard]] consteval bool is_versioned_root(std::meta::info registry, std::meta::info type) {
    const node view = decompose(registry, type);
    return view.is_registered && view.entry.kind == shape_kind::wrapper && view.entry.declares_versions;
}

// The versions that the root of a versioned protocol declares.
[[nodiscard]] consteval ::fixy::session::Versions versions_of(std::meta::info registry, std::meta::info type) {
    const node view = decompose(registry, type);
    if (!view.is_registered || view.entry.kind != shape_kind::wrapper || !view.entry.declares_versions) return {};
    return std::meta::extract<::fixy::session::Versions>(view.value);
}

// The first node of `type` that breaks a rule of the section on versions,
// and the rule, or none.  A protocol with no Versioned at its root has no
// Versioned below it either.  A protocol that a step carries is closed, so
// it is read on its own.
[[nodiscard]] consteval version_verdict first_version_fault(std::meta::info registry, std::meta::info type) {
    const node view = decompose(registry, type);
    if (!view.is_registered) return {};
    if (view.entry.kind != shape_kind::wrapper || !view.entry.declares_versions) {
        return detail::first_version_fault_at(registry, type, false, {}, false);
    }
    const ::fixy::session::Versions versions = std::meta::extract<::fixy::session::Versions>(view.value);
    if (versions.oldest > versions.current) return {version_fault::versions_out_of_order, view.type};
    return detail::first_version_fault_at(registry, view.next, true, versions, false);
}

// The protocol of one version: each choice keeps the branches whose label
// that version has, and each branch that is no label, and the Versioned at
// the root goes.  A Retired stays, so the version keeps its retired
// numbers.  The context is the version.  Complexity: one fold.
struct at_version_algebra {
    using result = std::meta::info;
    using context = std::uint32_t;
    std::meta::info registry{};

    template <class Child>
    consteval std::meta::info terminal(const node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info back(const node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info step(const node& view, context version, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, version));
    }
    template <class Child>
    consteval std::meta::info choice(const node& view, context version, const Child& child) const {
        stack<std::meta::info> kept{};
        for (const std::meta::info branch : view.branches) {
            const branch_head head = detail::head_of_branch(registry, branch);
            const bool is_kept = !head.is_label || head.label_key == std::meta::info{}
                              || is_in_version(label_span_of(head.label_key), version);
            if (is_kept) push(kept, child(branch, version));
        }
        return detail::rebuild_choice(registry, view, view.entry.shape, kept);
    }
    template <class Child>
    consteval std::meta::info binder(const node& view, context version, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, version));
    }
    template <class Child>
    consteval std::meta::info wrapper(const node& view, context version, const Child& child) const {
        if (view.entry.declares_versions) return child(view.next, version);
        return detail::rebuild_over(view, view.entry.shape, child(view.next, version));
    }
    template <class Child>
    consteval std::meta::info marker(const node& view, context version, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, version));
    }
    template <class Child>
    consteval std::meta::info named(const node& view, context version, const Child& child) const {
        return detail::fold_named(registry, view, view.entry.shape, child(view.next, version), *this, version);
    }
    consteval std::meta::info unregistered(const node& view, context) const { return view.type; }
};

// The protocol of version `version` of a versioned protocol.  The protocol
// must break no rule of the section on versions, and the version must be
// among its versions.
[[nodiscard]] consteval std::meta::info at_version_of(std::meta::info registry, std::meta::info type,
                                                      std::uint32_t version) {
    return fold(registry, type, at_version_algebra{registry}, version);
}

// The label that a digest reads in place of a label that declares the
// number N.  No protocol of a caller names it.
template <std::uint64_t N>
struct numbered_label {};

namespace detail {

// The payload with the label of its key replaced by numbered_label<N>, when
// the label declares the number N, or the payload as it is.
[[nodiscard]] consteval std::meta::info payload_with_numbered_label(std::meta::info registry, const node& step) {
    const std::meta::info key = step_label_key(registry, step);
    if (key == std::meta::info{}) return step.payload;
    const ::foundation::reflect::declared_stable_number declared = declared_label_number_of(key);
    if (!::foundation::reflect::is_valid_stable_number(declared) || !std::meta::has_template_arguments(step.payload))
        return step.payload;
    const std::meta::info label = label_name_of(key);
    const std::meta::info number =
        std::meta::substitute(^^numbered_label, {std::meta::reflect_constant(declared.value)});
    stack<std::meta::info> arguments{};
    for (const std::meta::info argument : template_arguments_run(step.payload)) {
        const bool is_label = std::meta::is_type(argument) && std::meta::dealias(argument) == label;
        push(arguments, is_label ? number : argument);
    }
    return std::meta::substitute(std::meta::template_of(step.payload), arguments);
}

}  // namespace detail

// The protocol with the label of each numbered label replaced by its number,
// so a digest of it reads the number of a label and not its name: a rename
// of a label keeps the digest, and a change of its number moves it.  The
// context is unused.  Complexity: one fold.
struct numbered_labels_algebra {
    using result = std::meta::info;
    using context = int;
    std::meta::info registry{};

    template <class Child>
    consteval std::meta::info terminal(const node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info back(const node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info step(const node& view, context ctx, const Child& child) const {
        const std::meta::info next = child(view.next, ctx);
        if (view.entry.payload_is_protocol) return std::meta::substitute(view.entry.shape, {view.payload, next});
        return std::meta::substitute(view.entry.shape, {detail::payload_with_numbered_label(registry, view), next});
    }
    template <class Child>
    consteval std::meta::info choice(const node& view, context ctx, const Child& child) const {
        stack<std::meta::info> mapped{};
        for (const std::meta::info branch : view.branches)
            push(mapped, child(branch, ctx));
        return detail::rebuild_choice(registry, view, view.entry.shape, mapped);
    }
    template <class Child>
    consteval std::meta::info binder(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info wrapper(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info marker(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info named(const node& view, context ctx, const Child& child) const {
        return detail::fold_named(registry, view, view.entry.shape, child(view.next, ctx), *this, ctx);
    }
    consteval std::meta::info unregistered(const node& view, context) const { return view.type; }
};

[[nodiscard]] consteval std::meta::info numbered_labels_of(std::meta::info registry, std::meta::info type) {
    return fold(registry, type, numbered_labels_algebra{registry}, 0);
}

// The protocol with each branch dropped whose head step carries the payload
// `arm`, in an Offer or in the Select of its dual.  Such a branch is a policy
// of one endpoint and no message of the wire, so a digest of the wire reads
// the protocol without it.  The
// context is unused.  Complexity: one fold, and one read of the head of each
// branch.
struct dropped_arms_algebra {
    using result = std::meta::info;
    using context = int;
    std::meta::info registry{};
    std::meta::info arm{};

    template <class Child>
    consteval std::meta::info terminal(const node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info back(const node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info step(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info choice(const node& view, context ctx, const Child& child) const {
        stack<std::meta::info> mapped{};
        for (const std::meta::info branch : view.branches) {
            const branch_head head = detail::head_of_branch(registry, branch);
            if (head.payload != std::meta::info{} && std::meta::dealias(head.payload) == arm) continue;
            push(mapped, child(branch, ctx));
        }
        return detail::rebuild_choice(registry, view, view.entry.shape, mapped);
    }
    template <class Child>
    consteval std::meta::info binder(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info wrapper(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info marker(const node& view, context ctx, const Child& child) const {
        return detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info named(const node& view, context ctx, const Child& child) const {
        return detail::fold_named(registry, view, view.entry.shape, child(view.next, ctx), *this, ctx);
    }
    consteval std::meta::info unregistered(const node& view, context) const { return view.type; }
};

[[nodiscard]] consteval std::meta::info dropped_arms_of(std::meta::info registry, std::meta::info type,
                                                        std::meta::info arm) {
    return fold(registry, type, dropped_arms_algebra{registry, std::meta::dealias(arm)}, 0);
}

}  // namespace fixy::session::transition
