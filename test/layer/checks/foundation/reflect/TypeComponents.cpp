// The compile-time checks of foundation/reflect/TypeComponents.h.

#include <foundation/reflect/TypeComponents.h>

namespace foundation::reflect {

namespace detail::type_components_self_test {

struct Needle {};
struct HoldsNeedle {
    Needle held;
};
struct DerivesNeedle : Needle {};
struct PointsAtNeedle {
    Needle* held = nullptr;
};
struct Unrelated {
    int value = 0;
};
struct SelfReferential {
    SelfReferential* next = nullptr;
    int value = 0;
};
template <class T>
struct Wrap {};
template <int N, class T>
struct MixedWrap {};
template <auto V>
struct ValueWrap {};

struct NeedleValue {
    Needle held{};
};

// The walk stops the build if it instantiates this template where the
// template is not a root.
template <class T>
struct Detonates {
    static_assert(sizeof(T) == 0, "the walk instantiated a specialization that it reached indirectly");
};

inline constexpr auto is_needle = [](TypeNode node) consteval { return node.type == ^^Needle; };

static_assert(any_component_satisfies<is_needle>(^^Needle));
static_assert(any_component_satisfies<is_needle>(^^Needle const&));
static_assert(any_component_satisfies<is_needle>(^^HoldsNeedle), "a member is a component");
static_assert(any_component_satisfies<is_needle>(^^DerivesNeedle), "a base is a component");
static_assert(any_component_satisfies<is_needle>(^^PointsAtNeedle), "a pointee is a component");
static_assert(any_component_satisfies<is_needle>(^^Needle[4]));
static_assert(any_component_satisfies<is_needle>(^^Wrap<Needle>));
static_assert(any_component_satisfies<is_needle>(^^MixedWrap<3, Needle>),
              "a template with a value parameter is still read for its type arguments");
static_assert(any_component_satisfies<is_needle>(^^ValueWrap<NeedleValue{}>),
              "the type of a value argument is a component");
static_assert(any_component_satisfies<is_needle>(^^Wrap<HoldsNeedle>),
              "a class that is not a specialization is read for members wherever the walk reaches it");
static_assert(first_component_satisfying<is_needle>(^^HoldsNeedle).type == ^^Needle,
              "the first accepted node is the one the walk answers with");
static_assert(first_component_satisfying<is_needle>(^^Unrelated).type == std::meta::info{},
              "a walk that accepts no node answers with a null type");

// A function hands out its return type and takes its parameters.  A
// pointer to member is a function from its class to its member.
struct Holder {};
struct HoldsFactory {
    Needle (*make)() = nullptr;
};
struct HoldsFunctionReference {
    Needle (&make)();
};
static_assert(any_component_satisfies<is_needle>(^^Needle (*)()), "a return type is a component");
static_assert(any_component_satisfies<is_needle>(^^void (*)(int, Needle const&) noexcept),
              "a parameter type is a component");
static_assert(any_component_satisfies<is_needle>(^^HoldsFactory), "a function pointer member is read");
static_assert(any_component_satisfies<is_needle>(^^HoldsFunctionReference), "a function reference member is read");
static_assert(any_component_satisfies<is_needle>(^^Needle Holder::*),
              "the member type of a pointer to member is a component");
static_assert(any_component_satisfies<is_needle>(^^int Needle::*), "the class of a pointer to member is a component");
static_assert(any_component_satisfies<is_needle>(^^void (Holder::*)(Needle) const&),
              "a parameter of a member function is a component");
static_assert(!any_component_satisfies<is_needle>(^^int (*)(double, ...)));
static_assert(!any_component_satisfies<is_needle>(^^long (Holder::*)() volatile&&));
static_assert(member_pointer_class_of(^^Needle Holder::*) == ^^Holder);
static_assert(member_pointer_class_of(^^Needle Holder::* const) == ^^Holder);
static_assert(member_pointer_class_of(^^long (Holder::*)() volatile&&) == ^^Holder);
static_assert(member_pointer_member_of(^^Needle Holder::* const) == ^^Needle);
static_assert(member_pointer_member_of(^^long (Holder::*)() volatile&&) == ^^long() volatile&&);
static_assert(member_pointer_member_of(^^Needle*) == std::meta::info{});
static_assert(member_pointer_member_of(^^Needle) == std::meta::info{});
static_assert(member_pointer_class_of(^^Needle*) == std::meta::info{});
static_assert(member_pointer_class_of(^^Needle) == std::meta::info{});

// A capture of a closure is a member.  The sixth GCC patch shows the field
// of each capture to a read with unchecked access, so the walk reads a
// closure as it reads a class: a capture by copy is a member held by value,
// and a capture by reference is a member of reference type.
inline constexpr auto captures_needle = [held = NeedleValue{}] { return sizeof(held); };
static_assert(any_component_satisfies<is_needle>(^^decltype(captures_needle)),
              "the walk sees the capture of a closure, so the compiler of the tree has the sixth patch");
static_assert(member_components_of(TypeNode{^^decltype(captures_needle), true}).begin()->is_held_by_value);

// A gate refuses a class whose state the walk cannot read: a class that is
// not empty and shows no member, such as a class that holds only an unnamed
// bit-field.  A compiler without the sixth patch gives a closure with captures
// this shape too, so the gate fails closed there.
inline constexpr auto captures_nothing = [] { return 7; };
struct HoldsOnlyAnUnnamedBitField {
    unsigned : 8;
};
static_assert(holds_unreadable_state(TypeNode{^^HoldsOnlyAnUnnamedBitField, true}));
static_assert(!holds_unreadable_state(TypeNode{^^decltype(captures_needle), true}), "a capture is a member");
static_assert(!holds_unreadable_state(TypeNode{^^decltype(captures_nothing), true}), "an empty closure holds nothing");
static_assert(!holds_unreadable_state(TypeNode{^^HoldsNeedle, true}));
static_assert(!holds_unreadable_state(TypeNode{^^int, true}));
static_assert(!holds_unreadable_state(TypeNode{^^HoldsOnlyAnUnnamedBitField, false}),
              "a node whose members the walk may not read is not read");

// Each data member node names its member, in declaration order, also a
// private one.  A member that is a reference gives its referent and
// was_reference.  A base node names no member and comes first.  A lambda with
// a capture shows its field exactly when its state is readable, so the pin
// holds on a compiler that shows no capture too.
class CountsCalls {
    int calls_ = 0;
    Needle const& held_;

public:
    explicit constexpr CountsCalls(Needle const& held) noexcept : held_{held} {}
    constexpr int operator()() noexcept { return ++calls_; }
};
struct DerivesCountsCalls : CountsCalls {
    long extra = 0;
};
consteval bool names_each_member() {
    const TypeNodeList counts = member_components_of(TypeNode{^^CountsCalls, true});
    const TypeNodeList derived = member_components_of(TypeNode{^^DerivesCountsCalls, true});
    const TypeNode first = *counts.begin();
    const TypeNode second = *(counts.begin() + 1);
    const bool is_capture_shown = member_components_of(TypeNode{^^decltype(captures_needle), true}).size() == 1;
    const bool is_first_a_value = (first.type == ^^int)&&first.is_held_by_value;
    const bool is_second_a_reference = (std::meta::type_of(second.member) == ^^Needle const&)
                                    && (second.type == ^^Needle) && second.was_reference && second.was_const;
    const bool is_base_first = derived.size() == 2 && (derived.begin()->member == std::meta::info{})
                            && std::meta::is_nonstatic_data_member((derived.begin() + 1)->member);
    return counts.size() == 2 && std::meta::is_nonstatic_data_member(first.member) && is_first_a_value
        && is_second_a_reference && !second.is_held_by_value && is_base_first
        && member_components_of(TypeNode{^^decltype(captures_nothing), true}).empty()
        && is_capture_shown != holds_unreadable_state(TypeNode{^^decltype(captures_needle), true});
}
static_assert(names_each_member());

static_assert(!any_component_satisfies<is_needle>(^^int));
static_assert(!any_component_satisfies<is_needle>(^^Unrelated));
static_assert(!any_component_satisfies<is_needle>(^^SelfReferential), "a cycle through a pointer ends the walk");
static_assert(!any_component_satisfies<is_needle>(^^Wrap<Unrelated>));

// A specialization reached through a template argument is read for its
// arguments and not instantiated.
static_assert(!any_component_satisfies<is_needle>(^^Wrap<Detonates<int>>));
static_assert(any_component_satisfies<is_needle>(^^Wrap<Detonates<Needle>>));
static_assert(!any_component_satisfies<is_needle>(^^Detonates<int> (*)(Detonates<long>)),
              "a return and a parameter type are read for their arguments and not instantiated");
// GCC instantiates the class of a pointer to member when it forms the
// type, so the class here is a harmless wrapper of the detonator.
static_assert(!any_component_satisfies<is_needle>(^^Detonates<int> Wrap<Detonates<long>>::*),
              "the two parts of a pointer to member are read for their arguments and not instantiated");

// The instantiating read.  A specialization that holds a Needle in a
// member that no argument names is seen only when the walk reads it.
template <class T>
struct BoxesNeedle {
    T tag{};
    Needle held{};
};
template <class T>
struct OnlyDeclared;
inline constexpr auto is_unreadable_class = [](TypeNode node) consteval {
    return std::meta::is_class_type(node.type) && !node.may_read_members;
};
constexpr SpecializationRead kInstantiating = SpecializationRead::Instantiating;

static_assert(!any_component_satisfies<is_needle>(^^BoxesNeedle<int>*));
static_assert(any_component_satisfies<is_needle, kInstantiating>(^^BoxesNeedle<int>*),
              "a pointee specialization is read for its members");
static_assert(any_component_satisfies<is_needle, kInstantiating>(^^Wrap<BoxesNeedle<int>>),
              "a specialization named by an argument is read for its members");
static_assert(any_component_satisfies<is_needle, kInstantiating>(^^BoxesNeedle<int> (*)()),
              "a specialization named by a return type is read for its members");
static_assert(any_component_satisfies<is_needle, kInstantiating>(^^int BoxesNeedle<long>::*),
              "a specialization named by a pointer to member is read for its members");
static_assert(first_component_satisfying<is_unreadable_class, kInstantiating>(^^OnlyDeclared<int>*).type
                  == ^^OnlyDeclared<int>,
              "a template with no definition stays unreadable, so a gate can refuse it");

// The life of a call names its bodies, and it has no component.  So a walk of a class
// with the brand of the call does not reach what a body holds, in each read.  A walk
// of a different class with the same arguments does.
template <class Name, class Body>
struct NamesABody {};
using NeedleLife = ::foundation::brand::CallLife<Unrelated, HoldsNeedle, Needle>;
static_assert(is_call_life(^^NeedleLife) && is_call_life(^^NeedleLife const) && !is_call_life(^^Wrap<NeedleLife>));
static_assert(argument_components_of(TypeNode{^^NeedleLife, true}).empty());
static_assert(!any_component_satisfies<is_needle>(^^Wrap<NeedleLife>)
              && !any_component_satisfies<is_needle, kInstantiating>(^^Wrap<NeedleLife>*));
static_assert(any_component_satisfies<is_needle>(^^Wrap<NamesABody<Unrelated, Needle>>));

}  // namespace detail::type_components_self_test

}  // namespace foundation::reflect
