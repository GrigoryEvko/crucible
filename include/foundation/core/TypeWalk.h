#pragma once

// The walk engine of the type gates: one walk over the kept parts of each
// class, which takes one predicate.
//
// A gate of the base asks one question of a type: does a value of it hold or
// reach a thing of some kind, such as a borrow, a writer of an owner or a
// brand.  Each gate reads the same classes again and again, and a read of a
// class by reflection costs some millions of compile instructions
// (foundation/core/TypeParts.h).  This header gives each gate one loop, one
// list, one bound and one door to the parts of a class, and it keeps the
// answer of each root for the translation unit.
//
//   TypeWalk                 the list of the nodes of one walk, and the door
//                            to the parts of a class
//   UnreadClassRule          what a walk does at a class that it cannot read:
//                            it stops the build, or it ends as a hit
//   drain_walk_              the loop: each node of the list goes to the
//                            visit of the predicate
//   run_walk_                one walk from a root, with no kept answer
//   run_walk_from_           one walk from a root node that the caller makes
//   kept_walk_v              the answer of one root in one region, one time
//                            in each unit (the kept answer)
//   is_clear_root_           the answer for the root of a gate, from the kept
//                            answers (the closure rule)
//   brand_free_type_         the class whose kept verdict serves each brand of
//                            a class whose brand changes no part (the key of
//                            one brand)
//   NamesBrand               the predicate "the type names the brand"
//   ReachesWriter            the predicate of the writer gates of a body, with
//                            the gates HoldsNoWriterOf, ReachesNoWriterOf,
//                            ReachesNoWriterOfEach and HoldsNoWriterOfEach
//
// Predicate
//   A predicate is a class.  Its fields are its parameters, each a reflection.
//     visit(walk, node)    true when the node is a hit.  It lists in the walk
//                          each node that the walk reads after this one, each
//                          in a region.  It is the whole rule of the gate
//     is_free(node)        optional: true for a node that is clear with no
//                          walk and no kept answer, such as a plain class
//     result(is_found)     optional: the answer that the unit keeps in place
//                          of the bool, such as the list of the classes that
//                          the walk met.  It has is_clear()
//     on_unreadable(node)  optional: the walk calls it at a class that it
//                          cannot read, in place of the stop of the build
//                          (the class that a walk cannot read)
//   The walk is a template on the class of the predicate alone, so a unit
//   instantiates it one time for each predicate, and not for each parameter.
//   The rule specialization-home refuses a specialization of a template of
//   this header in each other file, so no unit changes what a walk admits.
//
// Region
//   A node is a pair of a bare type and a region.  The engine gives a region
//   no meaning: the predicate moves each part into a region when it lists it.
//   So one list serves the rule of a gate for const and writable places, for
//   held and borrowed parts, and for the count of the steps from a root.  A
//   walk reads each pair one time, so a class that reaches itself ends the
//   walk.
//
// Bound
//   One walk takes at most walk_node_bound nodes.  A root that reaches more
//   stops the build with one message that names the root.
//
// Class that a walk cannot read
//   A walk reads the parts of a class only through open, held_parts and
//   direct_parts of its TypeWalk.  A class that the unit does not complete,
//   and a class whose state reflection does not show, stops the build there
//   with one message that names the class.  A class that is complete in one
//   unit and only declared in a second one would else give two answers in
//   one program (foundation/reflect/TypeComponents.h).  The walk then ends as
//   a hit, so no kept answer admits such a root.  A predicate that only names
//   a type, such as a tag in a type argument, lists it with push_named and
//   opens nothing.
//
//   A predicate that states on_unreadable(node) fails closed in place of the
//   stop: the walk calls on_unreadable with the node of the class and ends as
//   a hit, and the build goes on.  Its gate then answers no at such a class,
//   so a unit that only declares the class gets a refusal, and no unit gets
//   a door that a second unit refuses.  A predicate states it only when its
//   answer gates a door, and no code takes a different branch on the answer.
//   The bound stops the build for each predicate.
//
// Kept answer
//   The key of an answer is the class of the predicate, the region, the root
//   and the given types of the predicate.  A parameter that is new at each
//   call, such as a scope brand, is no key: the variable would hit at no
//   second call.  Such a predicate keeps an answer with no parameter, a wider
//   question or a list, and judges the parameter from it.  A read of a kept
//   answer is one conversion test (ClearWalkTest), which costs about 0.1 M
//   compile instructions.  A function that holds a given type only as a
//   reflection makes the test class with one substitute, about 1.7 M, one time
//   for each call and region (KeptTests).  No walk reads a kept answer in the
//   middle of its work, so no kept answer waits on itself.
//
// Key of one brand
//   Each call site of a mint with a fresh brand makes a class of its own, such
//   as the Ref<T const, Fresh> of get() of a View, so a kept answer keyed by
//   that class hits at no second call.  The brand of a Ref changes no part of
//   it: the class states second_brand_changes_no_part.  So a verdict that reads
//   no brand is the same for each brand, and brand_free_type_ gives one class
//   for them all, with the brand KeptVerdictBrand.  The niche statement of
//   foundation/core/Choice.h keeps its two walks under that class.  A predicate
//   that reads a brand, such as NamesBrand and the gate of a frame result,
//   keeps the full type.
//
// Closure rule
//   The class of a closure is unique to its lambda, so a kept answer of it
//   would hit at no second call.  The answer of a closure is the union of the
//   kept answers of the nodes that its visit lists.  The one step of
//   foundation/reflect/TypeComponents.h gives its captures, so a call site
//   makes no kept variable for its closure.
//
// Complexity: a walk is linear in the distinct pairs that the root reaches,
// times the scan of the list, at compile time only.

#include <foundation/Brand.h>
#include <foundation/TransferMarks.h>
#include <foundation/core/TypeParts.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/ConstevalList.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>

namespace foundation::core::detail {

// The regions of the nodes of a walk.  A predicate gives each one a name of its
// own and its meaning.
enum class WalkRegion : unsigned char {
    first,
    second,
    third,
    fourth,
    fifth,
};

// The count of the regions, and the most nodes that one walk takes.
inline constexpr std::size_t walk_region_room = 5;
inline constexpr std::size_t walk_node_bound = 512;

// One node of a walk: a bare type in a region.  kept is the reflection of the
// kept parts of a class, when a parent gave it (TypePart), and may_read tells
// that the class is complete.
struct WalkNode {
    std::meta::info type{};
    std::meta::info kept{};
    WalkRegion region = WalkRegion::first;
    bool may_read = false;
};

// What a walk does at a class that it cannot read (the class that a walk
// cannot read): it stops the build, or it ends as a hit and the build goes on.
enum class UnreadClassRule : unsigned char {
    stops_the_build,
    ends_as_a_hit,
};

// The rule of a predicate at a class that the walk cannot read: ends_as_a_hit
// for a predicate that states on_unreadable(node), and stops_the_build for each
// other predicate.
template <class Predicate>
inline constexpr UnreadClassRule unread_class_rule_v = requires(Predicate& predicate, WalkNode const& node) {
    predicate.on_unreadable(node);
} ? UnreadClassRule::ends_as_a_hit : UnreadClassRule::stops_the_build;

// The node of a type that a walk reaches other than by value.  The
// completeness query instantiates a specialization.
[[nodiscard]] consteval WalkNode reached_node_(std::meta::info type, WalkRegion region) {
    std::meta::info const bare = ::foundation::reflect::bare_type(type);
    return WalkNode{bare, std::meta::info{}, region, is_class_or_union_(bare) && std::meta::is_complete_type(bare)};
}

// True for a class with the shape of a closure: no name and no template
// arguments.  The captures of a closure show as its members.  A class with no
// name that code wrote has the shape too, and a walk reads its members in the
// same way.  A gate that admits more for a lambda asks is_lambda_class_.
[[nodiscard]] consteval bool is_closure_class_(std::meta::info type) {
    return std::meta::is_class_type(type) && !std::meta::has_identifier(type)
        && !std::meta::has_template_arguments(type);
}

// True for a class that tells whether it has a member that is not public.  By
// the standard ([meta.reflection.access.queries]) the query throws for a class
// that is not complete and for the class of a lambda, and it answers for each
// other class.  A query that throws is no constant, so the requirement is false.
template <std::meta::info Class>
concept TellsOfItsMembers_ = requires {
    typename std::bool_constant<std::meta::has_inaccessible_nonstatic_data_members(
        Class, std::meta::access_context::unprivileged())>;
};

// True for the class of a lambda, and for no other class: only a lambda is
// complete and does not tell of its members (TellsOfItsMembers_).
[[nodiscard]] consteval bool is_lambda_class_(std::meta::info type) {
    if (!is_closure_class_(type) || !std::meta::is_complete_type(type)) return false;
    std::meta::info const arguments[] = {std::meta::reflect_constant(type)};
    return !std::meta::extract<bool>(std::meta::substitute(^^TellsOfItsMembers_, arguments));
}

// The refusal of a class that a walk cannot read.  The walk instantiates it
// only for such a class, and the two assertions then stop the build: the first
// gives the cause and the cure, and the second names the class.  The condition
// depends on Class and is false for each class.
template <std::meta::info Class>
consteval bool refuse_unread_class_() {
    static_assert(Class == std::meta::info{},
                  "the walk of a gate reaches a class that it cannot read: the definition of the class is not "
                  "visible in this unit, or reflection shows no state of the class.  The gate reads each part that "
                  "it judges, so it gives no answer for such a class.  Include the header that defines the class.  "
                  "The next message names the class");
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Class));
    return true;
}

template <std::meta::info Class>
inline constexpr bool refuses_unread_class_v = refuse_unread_class_<Class>();

// Stops the build with the name of the class type (refuse_unread_class_).
consteval void stop_at_unread_class_(std::meta::info type) {
    std::meta::info const arguments[] = {std::meta::reflect_constant(type)};
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^refuses_unread_class_v, arguments)));
}

// The refusal of a root that reaches more nodes than walk_node_bound, in the
// form of refuse_unread_class_.
template <std::meta::info Root>
consteval bool refuse_walk_past_bound_() {
    static_assert(Root == std::meta::info{},
                  "the walk of a gate takes at most 512 types from one root, and this root reaches more: give the "
                  "gate a smaller root, such as the part that the body reads, or raise walk_node_bound of "
                  "foundation/core/TypeWalk.h.  The next message names the root");
    static_assert(Root == std::meta::info{}, std::meta::display_string_of(Root));
    return true;
}

template <std::meta::info Root>
inline constexpr bool refuses_walk_past_bound_v = refuse_walk_past_bound_<Root>();

// Stops the build with the name of the root type (refuse_walk_past_bound_).
consteval void stop_past_walk_bound_(std::meta::info root) {
    std::meta::info const arguments[] = {std::meta::reflect_constant(root)};
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^refuses_walk_past_bound_v, arguments)));
}

// The parts of a class with no part.  The door of a walk gives it for a type
// that is no class, and for a class that the walk cannot read.
inline constexpr TypeParts no_type_parts_v{};

// The bases and the members of one class, in their order, as held_parts of a
// TypeWalk gives them.  A part of a closure comes from the one step of
// foundation/reflect/TypeComponents.h: it has no kept reflection and no plain
// fact.  Like the kept parts, the run holds no member of a leaf type by value.
class HeldRun {
public:
    consteval HeldRun() noexcept : run_{no_type_parts_v.near} {}
    consteval HeldRun(TypeParts const& parts, std::size_t start)
        : run_{parts.run()}, start_{start}, size_{parts.size - start} {}
    consteval explicit HeldRun(::foundation::reflect::TypeNodeList const& stepped) : run_{no_type_parts_v.near} {
        for (::foundation::reflect::TypeNode const& node : stepped) {
            if (!is_leaf_(node.type) || node.was_reference) stepped_.push_back(node);
        }
        size_ = stepped_.size();
        is_stepped_ = true;
    }

    [[nodiscard]] consteval std::size_t size() const { return size_; }

    [[nodiscard]] consteval TypePart operator[](std::size_t index) const {
        if (!is_stepped_) return run_[start_ + index];
        ::foundation::reflect::TypeNode const& node = stepped_.begin()[index];
        unsigned char facts = 0;
        if (node.was_reference) facts = static_cast<unsigned char>(facts | bit_of_(PartFact::was_reference));
        if (node.was_const) facts = static_cast<unsigned char>(facts | bit_of_(PartFact::was_const));
        if (node.is_mutable) facts = static_cast<unsigned char>(facts | bit_of_(PartFact::is_mutable));
        return TypePart{node.type, std::meta::info{}, facts};
    }

private:
    PartRun run_;
    ::foundation::reflect::TypeNodeList stepped_{};
    std::size_t start_ = 0;
    std::size_t size_ = 0;
    bool is_stepped_ = false;
};

// The list of the nodes of one walk, and the door of the walk to the parts of
// a class.  The list holds each pair of a type and a region one time.  A node
// that the walk cannot read does not stand for a node of the same pair that it
// can read.  The list is one array that grows, as the lists of
// foundation/core/CaptureStore.h and foundation/core/KeyWalk.h, and it is a
// class and not std::vector (TypeNodeList of
// foundation/reflect/TypeComponents.h).  The walk keeps the rule of its
// predicate at a class that it cannot read (UnreadClassRule).  Complexity:
// linear in the list for each push.
class TypeWalk {
public:
    consteval TypeWalk(std::meta::info root, UnreadClassRule rule) noexcept : root_{root}, rule_{rule} {}
    TypeWalk(TypeWalk const&) = delete("a walk owns its list, so a copy would free the list two times");
    TypeWalk& operator=(TypeWalk const&) = delete("a walk owns its list, so a copy would free the list two times");
    // A destructor cannot be consteval, and a walk exists only in a constant
    // evaluation, so the branch is the only path.
    constexpr ~TypeWalk() {
        if consteval {
            delete[] nodes_;
        }
    }

    // Adds the node to the list, unless the list holds its pair or the type is
    // a leaf (is_leaf_ of foundation/core/TypeParts.h).  A predicate that can
    // hit a leaf type tests it before it lists it.
    consteval void push(WalkNode const& node) {
        std::meta::info const type = node.type;
        if (is_leaf_(type)) return;
        WalkNode const* const nodes = nodes_;
        std::size_t const size = size_;
        for (std::size_t index = 0; index < size; ++index) {
            if (nodes[index].type == type && nodes[index].region == node.region
                && (nodes[index].may_read || !node.may_read)) {
                return;
            }
        }
        if (size_ == capacity_) grow_();
        nodes_[size_] = node;
        ++size_;
    }

    // Adds a type that a class reaches other than by value: the target of a
    // reference, of a pointer or of a borrow, and a type argument whose
    // object the class holds.
    consteval void push_reached(std::meta::info type, WalkRegion region) { push(reached_node_(type, region)); }

    // Adds a part that its class holds by value, with its kept reflection.
    consteval void push_held(TypePart const& part, WalkRegion region) {
        push(WalkNode{part.type, part.kept, region, true});
    }

    // Adds a type that the predicate only names.  The walk asks no question of
    // the type, so it instantiates nothing.
    consteval void push_named(std::meta::info type, WalkRegion region) {
        push(WalkNode{::foundation::reflect::bare_type(type), std::meta::info{}, region, false});
    }

    [[nodiscard]] consteval bool has_next() const { return next_ < size_; }

    // The next node of the list.  The take of a node past the bound stops the
    // build (the bound).
    [[nodiscard]] consteval WalkNode take() {
        if (next_ == walk_node_bound) {
            is_stopped_ = true;
            stop_past_walk_bound_(root_);
        }
        return nodes_[next_++];
    }

    // A copy of the kept parts of the class of the node: its facts, its
    // arguments and its members.  A type that is no class has no part.  A
    // class that the walk cannot read stops the walk, by the rule of the walk
    // (the class that a walk cannot read).
    [[nodiscard]] consteval TypeParts open(WalkNode const& node) { return kept_parts_(node); }

    // The bases and the members of the class of the node, also the ones that
    // its kept parts hide: the members of a borrow and of an owner.  The one
    // step gives the captures of a closure (the closure rule).
    [[nodiscard]] consteval HeldRun held_parts(WalkNode const& node) {
        if (!is_class_or_union_(node.type)) return HeldRun{};
        if (is_closure_class_(node.type)) return HeldRun{direct_parts(node)};
        TypeParts const& parts = kept_parts_(node);
        if (!parts.hides_members) return HeldRun{parts, parts.member_start};
        return HeldRun{std::meta::extract<TypeParts const&>(kept_held_parts_of(node.type)), 0};
    }

    // True when a base or a member of the class of the node holds raw words
    // (holds_raw_words of TypeParts), also for a borrow and an owner, whose
    // kept parts read no member.  A closure states no type argument, so its
    // captures tell what it holds.  Only a borrow and an owner read their kept
    // held parts here, so the read makes no second kept variable of another
    // class.
    [[nodiscard]] consteval bool holds_raw_words(WalkNode const& node) {
        if (!is_class_or_union_(node.type) || is_closure_class_(node.type)) return false;
        TypeParts const& parts = kept_parts_(node);
        if (!parts.hides_members) return parts.holds_raw_words;
        return std::meta::extract<TypeParts const&>(kept_held_parts_of(node.type)).holds_raw_words;
    }

    // The bases and the members of the class of the node by the one step of
    // foundation/reflect/TypeComponents.h, each member of a leaf type too.  A
    // predicate that judges the direct members alone reads them here, because
    // the kept parts hold no leaf member and read each part by value.  A
    // class that the walk cannot read gives no part, and it stops the walk.
    [[nodiscard]] consteval ::foundation::reflect::TypeNodeList direct_parts(WalkNode const& node) {
        namespace refl = ::foundation::reflect;
        if (!is_class_or_union_(node.type)) return refl::TypeNodeList{};
        if (!node.may_read) {
            static_cast<void>(refuse_(node));
            return refl::TypeNodeList{};
        }
        refl::TypeNodeList parts =
            refl::member_components_of(refl::TypeNode{node.type, true}, refl::SpecializationRead::Instantiating);
        bool const shows_no_state = parts.empty() && !std::meta::has_template_arguments(node.type);
        if (shows_no_state && !std::meta::is_empty_type(node.type)) static_cast<void>(refuse_(node));
        return parts;
    }

    // True after the walk stopped: at the bound, or at a class that it cannot
    // read.  The walk then ends as a hit.
    [[nodiscard]] consteval bool is_stopped() const { return is_stopped_; }

    // The node of the class that the walk could not read, after a stop at such
    // a class under the rule ends_as_a_hit.  A null type at each other time.
    [[nodiscard]] consteval WalkNode unread_node() const { return unread_node_; }

private:
    // The kept parts of the class of the node, in the variable that keeps
    // them, or the parts of no class.
    [[nodiscard]] consteval TypeParts const& kept_parts_(WalkNode const& node) {
        if (!is_class_or_union_(node.type)) return no_type_parts_v;
        if (!node.may_read) return refuse_(node);
        TypeParts const& parts =
            std::meta::extract<TypeParts const&>(node.kept == std::meta::info{} ? kept_parts_of(node.type) : node.kept);
        if (parts.is_unreadable) return refuse_(node);
        return parts;
    }

    // Stops the walk at the class of the node, and gives the parts of no
    // class.  Under the rule stops_the_build, the build stops there with the
    // name of the class.  Under ends_as_a_hit, the walk keeps the node for
    // on_unreadable of its predicate.
    consteval TypeParts const& refuse_(WalkNode const& node) {
        is_stopped_ = true;
        if (rule_ == UnreadClassRule::ends_as_a_hit) {
            unread_node_ = node;
            return no_type_parts_v;
        }
        stop_at_unread_class_(node.type);
        return no_type_parts_v;
    }

    // Doubles the capacity, and moves each node into the new array.
    // Complexity: linear in the number of nodes.
    consteval void grow_() {
        std::size_t const capacity = capacity_ == 0 ? 16 : 2 * capacity_;
        WalkNode* const nodes = new WalkNode[capacity]{};
        for (std::size_t index = 0; index < size_; ++index)
            nodes[index] = nodes_[index];
        delete[] nodes_;
        nodes_ = nodes;
        capacity_ = capacity;
    }

    std::meta::info root_{};
    UnreadClassRule rule_ = UnreadClassRule::stops_the_build;
    WalkNode unread_node_{};
    WalkNode* nodes_ = nullptr;
    std::size_t size_ = 0;
    std::size_t capacity_ = 0;
    std::size_t next_ = 0;
    bool is_stopped_ = false;
};

// Calls on_unreadable of the predicate with the node of the class at which the
// walk stopped, when the walk stopped at a class that it cannot read under the
// rule ends_as_a_hit (the class that a walk cannot read).
template <class Predicate>
consteval void end_at_unread_class_(TypeWalk const& walk, Predicate& predicate) {
    if constexpr (unread_class_rule_v<Predicate> == UnreadClassRule::ends_as_a_hit) {
        WalkNode const unread = walk.unread_node();
        if (unread.type != std::meta::info{}) predicate.on_unreadable(unread);
    }
}

// The loop of a walk: each node of the list goes to the visit of the
// predicate, which lists the nodes that follow.  True at the first hit, and
// after the walk stopped, with the call of on_unreadable at a class that the
// walk cannot read.
template <class Predicate>
[[nodiscard]] consteval bool drain_walk_(TypeWalk& walk, Predicate& predicate) {
    while (walk.has_next()) {
        WalkNode const node = walk.take();
        if (walk.is_stopped() || predicate.visit(walk, node) || walk.is_stopped()) {
            ::foundation::core::detail::end_at_unread_class_(walk, predicate);
            return true;
        }
    }
    return false;
}

// One walk of the predicate from the root in the region, with no kept answer.
// True when the walk meets a hit.  Each call of a template of this header from
// a template has its full name: a call with no qualifier would also take an
// overload that a file declares beside the class of its predicate.
template <class Predicate>
[[nodiscard]] consteval bool run_walk_(Predicate predicate, std::meta::info root, WalkRegion region) {
    TypeWalk walk{root, unread_class_rule_v<Predicate>};
    walk.push_reached(root, region);
    return ::foundation::core::detail::drain_walk_(walk, predicate);
}

// One walk of the predicate from a root node that the caller makes, with no
// kept answer.  run_walk_ reads the bare type of its root and asks whether the
// root is complete, which instantiates a specialization.  A predicate that only
// names its root, or that reads the root as it is spelled, starts here.
template <class Predicate>
[[nodiscard]] consteval bool run_walk_from_(Predicate predicate, WalkNode const& root) {
    TypeWalk walk{root.type, unread_class_rule_v<Predicate>};
    walk.push(root);
    return ::foundation::core::detail::drain_walk_(walk, predicate);
}

// The answer of one walk that a unit keeps: true for a hit, or the result of a
// predicate that states one.
template <class Predicate>
[[nodiscard]] consteval auto keep_walk_(Predicate predicate, std::meta::info root, WalkRegion region) {
    TypeWalk walk{root, unread_class_rule_v<Predicate>};
    walk.push_reached(root, region);
    bool const is_found = ::foundation::core::detail::drain_walk_(walk, predicate);
    if constexpr (requires { predicate.result(is_found); }) {
        return predicate.result(is_found);
    } else {
        return is_found;
    }
}

// The kept answer of the predicate with the given types for one root in one
// region (the kept answer).
template <class Predicate, WalkRegion Region, class Root, class... Given>
inline constexpr auto kept_walk_v =
    ::foundation::core::detail::keep_walk_(Predicate{std::meta::dealias(^^Given)...}, ^^Root, Region);

// True when a kept answer tells that the walk met no hit.
template <class Kept>
[[nodiscard]] consteval bool is_clear_answer_(Kept const& kept) {
    if constexpr (requires { kept.is_clear(); }) {
        return kept.is_clear();
    } else {
        return !kept;
    }
}

// The class that a pointer to a root converts to when its kept answer in the
// region is clear, and a pointer to no other root.
template <class Predicate, WalkRegion Region, class... Given>
struct ClearWalkTest final {
    template <class Root>
        requires(::foundation::core::detail::is_clear_answer_(kept_walk_v<Predicate, Region, Root, Given...>))
    consteval ClearWalkTest(Root*) noexcept {}
};

// The test classes of the kept answers of one predicate, one for each region.
// named gives the tests of a predicate whose given types the caller names:
// the names cost nothing.  made_for gives the tests of a predicate whose one
// given type the caller holds as a reflection: the first read of a region
// makes its test class with one substitute.
class KeptTests {
public:
    // The tests of no predicate.  named and made_for fill them.
    consteval KeptTests() noexcept = default;

    template <class Predicate, class... Given>
    [[nodiscard]] static consteval KeptTests named() {
        KeptTests tests{};
        tests.tests_[0] = ^^ClearWalkTest<Predicate, WalkRegion::first, Given...>;
        tests.tests_[1] = ^^ClearWalkTest<Predicate, WalkRegion::second, Given...>;
        tests.tests_[2] = ^^ClearWalkTest<Predicate, WalkRegion::third, Given...>;
        tests.tests_[3] = ^^ClearWalkTest<Predicate, WalkRegion::fourth, Given...>;
        tests.tests_[4] = ^^ClearWalkTest<Predicate, WalkRegion::fifth, Given...>;
        return tests;
    }

    template <class Predicate>
    [[nodiscard]] static consteval KeptTests made_for(std::meta::info given) {
        KeptTests tests{};
        tests.predicate_ = ^^Predicate;
        tests.given_ = given;
        return tests;
    }

    // The test class of the region.
    [[nodiscard]] consteval std::meta::info of(WalkRegion region) {
        std::meta::info& test = tests_[static_cast<std::size_t>(region)];
        if (test == std::meta::info{}) {
            std::meta::info const arguments[] = {predicate_, std::meta::reflect_constant(region), given_};
            test = std::meta::substitute(^^ClearWalkTest, arguments);
        }
        return test;
    }

private:
    std::meta::info tests_[walk_region_room]{};
    std::meta::info predicate_{};
    std::meta::info given_{};
};

// True when the answer of the node is clear: a leaf, a node that the predicate
// states as free, or a node whose kept answer is clear.  The read is the read
// of is_plain_class_ of foundation/core/TypeParts.h, with the constraint of
// ClearWalkTest, so a type with no answer is not clear.
template <class Predicate>
[[nodiscard]] consteval bool is_clear_node_(Predicate const& predicate, WalkNode const& node, KeptTests& tests) {
    if (is_leaf_(node.type)) return true;
    if constexpr (requires { predicate.is_free(node); }) {
        if (predicate.is_free(node)) return true;
    }
    return std::meta::is_convertible_type(std::meta::add_pointer(node.type), tests.of(node.region));
}

// True when the walk of the predicate from the root of a gate in the region
// meets no hit, from the kept answers.  tests are the tests of the same
// predicate.  A closure asks the answer of each node that its visit lists (the
// closure rule), and each other root asks its own kept answer.  Complexity: one
// read for each capture of a closure, and the walk of each node one time in the
// unit.
template <class Predicate>
[[nodiscard]] consteval bool is_clear_root_(Predicate predicate, std::meta::info root, WalkRegion region,
                                            KeptTests& tests) {
    WalkNode const start = reached_node_(root, region);
    if (!is_closure_class_(start.type)) return ::foundation::core::detail::is_clear_node_(predicate, start, tests);
    TypeWalk walk{start.type, unread_class_rule_v<Predicate>};
    if (predicate.visit(walk, start) || walk.is_stopped()) {
        ::foundation::core::detail::end_at_unread_class_(walk, predicate);
        return false;
    }
    while (walk.has_next()) {
        WalkNode const node = walk.take();
        if (walk.is_stopped() || !::foundation::core::detail::is_clear_node_(predicate, node, tests)) return false;
    }
    return true;
}

// is_clear_root_ for a predicate whose given types the caller names, with the
// tests of KeptTests::named.  A function that is no template calls this form:
// a call of KeptTests::named there has no argument, so the compiler would
// evaluate it in each unit that includes the function.
template <class Predicate, class... Given>
[[nodiscard]] consteval bool is_clear_named_root_(std::meta::info root, WalkRegion region) {
    KeptTests tests = KeptTests::named<Predicate, Given...>();
    return ::foundation::core::detail::is_clear_root_(Predicate{std::meta::dealias(^^Given)...}, root, region, tests);
}

// What the list of the held values of a class does with a plain part: a class
// whose parts at each depth are values, with no borrow, no owner and no secret
// (foundation/core/TypeParts.h).  A predicate that asks for one of those skips
// it, and a predicate that reads the places of the members lists it.
enum class PlainPartRule : unsigned char {
    lists,
    skips,
};

// Lists, in the region of the node, each value that the class of the node
// holds in its own bytes: each base, each member, and each element that the
// bytes of the class can hold with no member that names it, such as the value
// of a HandoffSlot (holds_raw_words of TypeParts).  The rule tells whether the
// list takes a plain part.
// So an owner names its elements in one way for each predicate: by a member of
// their type, as the union of a FixedList does, or by its type arguments.  The
// marks by_arguments and payload_cell of foundation/Transfer.h tell which
// arguments are elements, and each other class gives all of them.  A class with
// raw words that names no element stops the build when the walk reads its parts
// (refuse_unstated_raw_words_ of foundation/core/TypeParts.h).  A reference and
// a tag, which is an incomplete class, hold no value.
consteval void list_held_values_(TypeWalk& walk, WalkNode const& node, PlainPartRule rule) {
    HeldRun const held = walk.held_parts(node);
    for (std::size_t index = 0; index < held.size(); ++index) {
        TypePart const part = held[index];
        if (part.has(PartFact::was_reference)) continue;
        if (rule == PlainPartRule::skips && part.has(PartFact::is_plain)) continue;
        walk.push_held(part, node.region);
    }
    if (!walk.holds_raw_words(node)) return;
    TypeParts const parts = walk.open(node);
    PartRun const run = parts.run();
    bool const is_payload_cell =
        ::foundation::reflect::carries_annotation(node.type, ^^::foundation::transfer::payload_cell);
    for (std::size_t index = 0; index < parts.argument_count; ++index) {
        TypePart const argument = run[index];
        if (argument.has(PartFact::was_reference)) continue;
        if (parts.states_by_arguments && !argument.has(PartFact::is_owned)) continue;
        if (is_payload_cell && !argument.has(PartFact::is_first)) continue;
        WalkNode const reached = reached_node_(argument.type, node.region);
        if (!is_class_or_union_(reached.type) || reached.may_read) walk.push(reached);
    }
}

// The mark of a class template of the base with two type arguments, whose
// second one is a brand that changes no part of the class (the key of one
// brand), such as Ref<T, Brand> of foundation/core/Ref.h.  No base, no
// member, no constraint of a member and no member type of a specialization
// reads the brand other than as a name, and no specialization of the template
// is for one brand.  So each fact of the parts of a specialization holds for
// each brand.  The engine trusts the mark only in the base, and the check file
// of each marked class pins one member list for each kind of brand.
struct second_brand_changes_no_part final {};

// The brand of the key class of a verdict that serves each brand (the key of
// one brand).  No door gives a value of it.
struct KeptVerdictBrand final {};

// The class whose kept verdict serves the type, for a verdict that reads no
// brand (the key of one brand): a specialization of a class template of the
// base with the mark second_brand_changes_no_part, with KeptVerdictBrand in
// place of its second type argument.  Each other type is its own key, also a
// marked class of another shape.  The type is bare.
[[nodiscard]] consteval std::meta::info brand_free_type_(std::meta::info type) {
    if (!std::meta::is_class_type(type) || !std::meta::has_template_arguments(type)) return type;
    if (!::foundation::reflect::carries_annotation(type, ^^second_brand_changes_no_part)
        || !::foundation::reflect::is_class_of_the_base_(type)) {
        return type;
    }
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(type);
    if (arguments.size() != 2 || !std::meta::is_type(arguments[0]) || !std::meta::is_type(arguments[1])) return type;
    return std::meta::substitute(std::meta::template_of(type), {arguments[0], ^^KeptVerdictBrand});
}

// True when the class states brand as its member brand_type: a carrier of
// the brand.  The one read of the members finds the alias by its name.
// Complexity: linear in the members of the class, at compile time only.
[[nodiscard]] consteval bool states_brand_(std::meta::info type, std::meta::info brand) {
    if (!std::meta::is_class_type(type) || !std::meta::is_complete_type(type)) {
        return false;
    }
    std::meta::info const alias =
        ::foundation::reflect::member_named_in(type, std::meta::access_context::unprivileged(), "brand_type");
    return alias != std::meta::info{} && std::meta::is_type_alias(alias) && std::meta::dealias(alias) == brand;
}

// The class that a pointer to a class with no part converts to, and a pointer
// to no other class.  A class with no part is no borrow and no owner, the walk
// can read it, and its kept parts list no argument, no base and no member: each
// member and each type argument of it is of a leaf type.  The read is the read
// of is_plain_class_ of foundation/core/TypeParts.h, which calls no substitute.
struct NoPartTest final {
    template <class Class>
        requires(type_parts_v<Class>.size == 0 && !type_parts_v<Class>.hides_members
                 && !type_parts_v<Class>.is_unreadable)
    consteval NoPartTest(Class*) noexcept {}
};

// The predicate "the type names the brand": the type is the brand, or a
// specialization that names it at a depth of its type arguments.  A hit is the
// brand.  A specialization lists each type argument, bare, in the region of
// its node, and a pointer, an array and a function type name nothing.  The
// walk names each type and asks nothing of it, so it opens no class and
// completes no class.  The region named of ReachesWriter is this predicate,
// and names_brand of foundation/core/Choice.h asks it of a type.  The brand is
// a class (IsBrand of foundation/Brand.h), so the list, which holds no leaf
// type, holds each type that can be the brand.  The walk reads the arguments of
// the life of a call too, because a class can take the type of a member from them.
struct NamesBrand {
    std::meta::info brand{};

    // Lists each type argument of a specialization in the region.
    static consteval void list_named_(TypeWalk& walk, std::meta::info type, WalkRegion region) {
        if (!std::meta::has_template_arguments(type)) return;
        for (std::meta::info const argument : ::foundation::reflect::read_template_arguments(type)) {
            if (std::meta::is_type(argument)) walk.push_named(::foundation::reflect::bare_type(argument), region);
        }
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        if (node.type == brand) return true;
        list_named_(walk, node.type, node.region);
        return false;
    }
};

// The predicate "a value of the root reaches a writer of a target": a place
// that is not const and whose type is a target.  A gate of a body door asks it
// of the captures of the body, so the body can write no object of the target
// through a capture.
//
// Targets
//   holder  a place of this type is a hit, such as the arena of an epoch
//   brand   a place whose type names the brand at a depth of its template
//           arguments, or states it as its member brand_type, is a hit.  A
//           place of the brand type itself holds no value and is no hit
//   holder_test
//           a class that a pointer to each holder of a family converts to,
//           such as each array type that a door builds.  A place of a class
//           whose pointer converts to it is a hit (ReachesWriterOfEach)
//   A null reflection asks nothing.
//
// Const rule
//   C++ const is shallow.  A const place makes const only the parts that it
//   holds by value, and not a mutable member.  The target of a pointer, of a
//   reference and of a borrow keeps its own const, so a const pointer, a const
//   reference to a Ref and a const Ref of an owner still reach the object of
//   the owner as a writer.
//
// Regions
//   writable   a place that is not const.  The hit test reads only this region
//   read_only  a const place
//   named      a type that the type of a writable place names in its template
//              arguments.  It is a hit when it is the brand, and it lists its
//              own type arguments (NamesBrand).  The walk opens no class of
//              this region
//   owned      the bytes of the root itself: the root and each part that it
//              holds by value, at each depth.  No place of this region is a
//              hit.  A gate starts here when a value in the root is a
//              different object than its target, such as a copy of an array in
//              a body that builds a new array.  A gate starts in writable when
//              a value in the root can hold what the gate keeps in, such as a
//              Ref of an epoch
//
// What a node of writable, read_only or owned lists
//   - A pointer gives its target, a function type its result and each
//     parameter, and a pointer to member its class and its member type, each
//     with its own const.
//   - An array gives its element in its own region.  An array that the walk
//     reaches through a reference or a pointer gives no element of a class
//     type: it is a hit, so the gate fails closed there.
//   - A class or a union gives each base and each member.  A part by value
//     stays in the region of the class, a const member goes to read_only, and
//     a mutable member to writable.  A part by value of a class in owned stays
//     in owned.  A reference member gives its referent with its own const.  A
//     borrow and an owner give their members too, so the target of their
//     pointer keeps its own const.
//   - A class can hold a value of a type argument with no member of that type,
//     in its own bytes.  The walk reads the template arguments of a class only
//     when the class states that it holds their values: by_arguments{} or
//     payload_cell{} of foundation/Transfer.h.  A type argument of each other
//     class can be a phantom type that the class holds no value of, such as
//     the owner of a context.  The walk reads each argument of such a class,
//     also an incomplete one, so it has no tag to skip.
//   - A class with no part gives nothing: each member and each type argument
//     of it is of a leaf type.  The walk does not open such a class
//     (NoPartTest), and its kept answer is clear with no walk (is_free).
//
// A class that the walk cannot read stops the build at the door of the engine,
// and so does a root that reaches more nodes than the bound.
struct ReachesWriter {
    static constexpr WalkRegion writable = WalkRegion::first;
    static constexpr WalkRegion read_only = WalkRegion::second;
    static constexpr WalkRegion named = WalkRegion::third;
    static constexpr WalkRegion owned = WalkRegion::fourth;

    std::meta::info holder{};
    std::meta::info brand{};
    std::meta::info holder_test{};

    [[nodiscard]] static consteval WalkRegion region_of_const_(bool is_const) {
        return is_const ? read_only : writable;
    }

    // The region of a part that a place of the region holds by value.  A part
    // of the bytes of the root stays there.  Each other part is const when it
    // is declared const or when its place is const.
    [[nodiscard]] static consteval WalkRegion region_of_held_(WalkRegion place, bool is_const) {
        if (place == owned) return owned;
        return region_of_const_(is_const || place == read_only);
    }

    // True when the type of a writable place is the holder, a class that the
    // holder test takes, or a type that states the brand.  The test asks only
    // a class that the walk can read, so it completes no class.
    [[nodiscard]] consteval bool is_target_(WalkNode const& node) const {
        std::meta::info const type = node.type;
        if (holder != std::meta::info{} && type == holder) return true;
        if (holder_test != std::meta::info{} && node.may_read && is_class_or_union_(type)
            && std::meta::is_convertible_type(std::meta::add_pointer(type), holder_test)) {
            return true;
        }
        return brand != std::meta::info{} && type != brand && states_brand_(type, brand);
    }

    // True for a class with no part that the walk can read (NoPartTest).  A
    // visit of such a class lists nothing.
    [[nodiscard]] static consteval bool has_no_part_(WalkNode const& node) {
        return is_class_or_union_(node.type) && node.may_read && !is_closure_class_(node.type)
            && std::meta::is_convertible_type(std::meta::add_pointer(node.type), ^^NoPartTest);
    }

    // A class with no part is clear with no walk, unless its own place can be
    // a hit: a writable place of a target type, or a writable place of a walk
    // that looks for a brand, whose type can name the brand.
    [[nodiscard]] consteval bool is_free(WalkNode const& node) const {
        if (node.region == named) return false;
        if (node.region == writable && (brand != std::meta::info{} || is_target_(node))) return false;
        return has_no_part_(node);
    }

    // Lists each component of a pointer, a function type, a pointer to member
    // or a class that holds its arguments.  A component that is a reference, or
    // one of a type that keeps its own const, takes the region of its own
    // const.  Each other component is a value that its holder holds.
    static consteval void list_components_(TypeWalk& walk, WalkNode const& node, bool keeps_own_const) {
        namespace refl = ::foundation::reflect;
        constexpr refl::SpecializationRead read = refl::SpecializationRead::Instantiating;
        for (refl::TypeNode const& component : refl::argument_components_of(refl::TypeNode{node.type, false}, read)) {
            bool const takes_own_const = keeps_own_const || component.was_reference;
            walk.push_reached(component.type, takes_own_const ? region_of_const_(component.was_const)
                                                              : region_of_held_(node.region, component.was_const));
        }
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        namespace tr = ::foundation::transfer;
        std::meta::info const type = node.type;
        if (node.region == named) return NamesBrand{brand}.visit(walk, node);
        if (node.region == writable && is_target_(node)) return true;
        if (std::meta::is_pointer_type(type)) {
            // The one component of a pointer is its target, with its own const.
            std::meta::info const target = std::meta::dealias(std::meta::remove_pointer(type));
            walk.push_reached(target, region_of_const_(std::meta::is_const_type(target)));
            return false;
        }
        if (std::meta::is_function_type(type) || std::meta::is_member_pointer_type(type)) {
            list_components_(walk, node, true);
            return false;
        }
        if (std::meta::is_array_type(type)) {
            std::meta::info const element = ::foundation::reflect::bare_type(std::meta::remove_all_extents(type));
            if (!node.may_read && is_class_or_union_(element)) return true;
            walk.push(WalkNode{element, std::meta::info{}, node.region, node.may_read});
            return false;
        }
        if (!is_class_or_union_(type)) return false;
        if (brand != std::meta::info{} && node.region == writable) NamesBrand::list_named_(walk, type, named);
        if (has_no_part_(node)) return false;
        HeldRun const held = walk.held_parts(node);
        if (walk.is_stopped()) return true;
        // Only a specialization has arguments to list.
        if (std::meta::has_template_arguments(type)
            && (tr::detail::states_by_arguments(type) || tr::detail::states(type, ^^tr::payload_cell))) {
            list_components_(walk, node, false);
        }
        for (std::size_t index = 0; index < held.size(); ++index) {
            TypePart const part = held[index];
            if (part.has(PartFact::was_reference)) {
                walk.push_reached(part.type, region_of_const_(part.has(PartFact::was_const)));
            } else if (part.has(PartFact::is_mutable) && node.region != owned) {
                walk.push_held(part, writable);
            } else {
                walk.push_held(part, region_of_held_(node.region, part.has(PartFact::was_const)));
            }
        }
        return false;
    }
};

// ReachesWriter for each holder of a family at one time.  Test is a class
// that a pointer to each holder of the family converts to, through a
// constructor that takes such a pointer, and that a pointer to no other class
// of the gate converts to.  The predicate takes no given type, so the unit
// keeps one answer of each root for the family.  It holds the writer walk with
// the test as its one target, and each visit and each free node is one of that
// walk.
template <class Test>
struct ReachesWriterOfEach final {
    ReachesWriter writer{std::meta::info{}, std::meta::info{}, ^^Test};

    [[nodiscard]] consteval bool is_free(WalkNode const& node) const { return writer.is_free(node); }
    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const { return writer.visit(walk, node); }
};

}  // namespace foundation::core::detail

namespace foundation::core {

// A body that holds and reaches no writer of a target (ReachesWriter).  The
// body itself is a place that is not const: no value in its bytes, and no
// place that a capture reaches, is a place that is not const and whose type is
// a target.  The first target is a holder, and the second one, when a gate
// gives it, is a brand.  The gate of the captures of an epoch body is an
// instance: a body that holds a Ref of the epoch by value could keep it past
// the epoch.
//
// The gate reads the captures of the body and no call of it, as each gate of
// foundation/core/DoorGates.h does, and it judges by type: a body that reaches
// an object of the type of the target is refused, also when it is a different
// object.  The targets are named types, so the kept answer of each capture
// type hits at each call of the gate with the same targets.  The answer of a
// closure is the union of the kept answers of its captures.
//
// ReachesNoLoanKey of foundation/core/Frame.h is no instance of this gate, for
// two causes.  Its target has a brand that is new at each call, so its kept
// answer is the reach list of foundation/core/KeyWalk.h with no brand, and the
// gate judges the brand from the list, where this gate keeps one answer for
// each named target.  And the key walk has a rule of its own for the parts
// that it follows, which is not the const rule of this walk.
template <class Body, class... Targets>
concept HoldsNoWriterOf =
    detail::is_clear_named_root_<detail::ReachesWriter, Targets...>(^^Body, detail::ReachesWriter::writable);

// A body that reaches no writer of a target: HoldsNoWriterOf for what the body
// reaches through a pointer, a reference or a borrow alone.  The walk starts in
// the region owned, so a value in the bytes of the body itself is no hit.  A
// gate asks this form when a value in the body is a different object than its
// target.  The gate of a body of build_fixed_array of foundation/core/Array.h
// is an instance: a copy of an array in the body is a different object than
// the array that the door builds.
template <class Body, class... Targets>
concept ReachesNoWriterOf =
    detail::is_clear_named_root_<detail::ReachesWriter, Targets...>(^^Body, detail::ReachesWriter::owned);

// A body that reaches no writer of a holder of a family: ReachesNoWriterOf for
// each holder type that the class Test takes, at one time (ReachesWriterOfEach).
// The walk lists the same nodes as the walk for one holder type, and its hit
// test holds for each place where that walk has a hit.  So a body that this
// gate admits passes ReachesNoWriterOf for each holder type of the family, and
// the unit keeps one answer of each capture type for them all.  A gate asks
// this form first, and the form for its one holder type only for a body that
// this gate refuses.
template <class Body, class Test>
concept ReachesNoWriterOfEach =
    detail::is_clear_named_root_<detail::ReachesWriterOfEach<Test>>(^^Body, detail::ReachesWriter::owned);

// A place that is not const and that holds and reaches no writer of a holder of a
// family: HoldsNoWriterOf for each holder type that the class Test takes.  The walk
// starts in the region writable, so a holder in the bytes of the place is a hit.
template <class Body, class Test>
concept HoldsNoWriterOfEach =
    detail::is_clear_named_root_<detail::ReachesWriterOfEach<Test>>(^^Body, detail::ReachesWriter::writable);

}  // namespace foundation::core
