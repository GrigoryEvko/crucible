// The compile-time checks of foundation/core/DoorGates.h.

#include <foundation/core/DoorGates.h>

#include <foundation/core/Region.h>

#include <type_traits>

namespace foundation::core {

namespace detail::door_gates_checks {

// A linear class, and a class that is linear through a member.
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] Token {
    int handle = 0;
    constexpr explicit Token(int value) noexcept : handle{value} {}
    Token(Token&&) noexcept = default;
    Token(Token const&) = delete;
    constexpr Token& operator=(Token&& other) noexcept {
        handle = other.handle;
        return *this;
    }
};
struct HoldsToken {
    Token held;
};

// The bodies of the checks.  A plain body holds a count.  A reader holds a
// const reference to a token, which is a borrow of the caller.  A keeper holds
// a reference to a pointer, which is a borrow slot that the caller reads after
// the call.  A linear body holds a token by value, alone or in a class.  A
// body with the two faults holds a token and a slot.
struct PlainBody {
    int count = 0;
    void operator()(int& value) const noexcept { value += count; }
};
struct ReadsToken {
    Token const& token;
    void operator()(int& value) const noexcept { value += token.handle; }
};
struct KeepsPointer {
    int*& slot;
    void operator()(int& value) const noexcept { slot = &value; }
};
struct HoldsTokenBody {
    Token held;
    void operator()(int& value) const noexcept { value += held.handle; }
};
struct HoldsHolderBody {
    HoldsToken holder;
    void operator()(int& value) const noexcept { value += holder.held.handle; }
};
struct HoldsTokenKeepsPointer {
    Token held;
    int*& slot;
    void operator()(int& value) const noexcept { slot = &value; }
};

// FrameGates admits a body that holds no linear value and stores no borrow
// outside the door.  A const reference to a token is no linear value of the
// body.
static_assert(FrameGates<PlainBody> && FrameGates<ReadsToken> && FrameGates<PlainBody&&> && FrameGates<int>);
static_assert(!FrameGates<KeepsPointer> && !FrameGates<HoldsTokenBody> && !FrameGates<HoldsHolderBody>);
static_assert(!FrameGates<HoldsTokenKeepsPointer>);

// LinearBody is the refusal of HoldsNoLinearValue, and StoringBody is the
// refusal of StoresNoBorrowOutside for a body that holds no linear value.
static_assert(LinearBody<HoldsTokenBody> && LinearBody<HoldsHolderBody> && LinearBody<HoldsTokenBody&&>);
static_assert(!LinearBody<PlainBody> && !LinearBody<ReadsToken> && !LinearBody<KeepsPointer>);
static_assert(StoringBody<KeepsPointer> && StoringBody<KeepsPointer&&>);
static_assert(!StoringBody<PlainBody> && !StoringBody<ReadsToken> && !StoringBody<HoldsTokenBody>);

// A body with the two faults is a linear body and no storing body, so the
// linear twin of a door gives its reason alone.
static_assert(LinearBody<HoldsTokenKeepsPointer> && !StoringBody<HoldsTokenKeepsPointer>);

// Each body type gets exactly one of the three verdicts: the gates admit it,
// it is a linear body, or it is a storing body.  So the gates-alone twin, the
// linear twin and the store twin of one door never bind to one body.
template <class Body>
inline constexpr int verdict_count_v =
    (FrameGates<Body> ? 1 : 0) + (LinearBody<Body> ? 1 : 0) + (StoringBody<Body> ? 1 : 0);
static_assert(verdict_count_v<PlainBody> == 1 && verdict_count_v<ReadsToken> == 1
              && verdict_count_v<KeepsPointer> == 1);
static_assert(verdict_count_v<HoldsTokenBody> == 1 && verdict_count_v<HoldsHolderBody> == 1);
static_assert(verdict_count_v<HoldsTokenKeepsPointer> == 1 && verdict_count_v<int> == 1);
static_assert(verdict_count_v<PlainBody&> == 1 && verdict_count_v<KeepsPointer&> == 1);

// A named body is the type that a door deduces for an lvalue.  StoringBody
// reads that form as StoresNoBorrowOutside does: a named body with a View
// member is a borrow slot of its own, and the same body with no name is none.
struct HoldsView {
    View<int> kept{};
    void operator()(View<int> run) noexcept { kept = run; }
};
static_assert(StoringBody<HoldsView&> && !StoringBody<HoldsView> && !StoringBody<HoldsView&&>);
static_assert(FrameGates<HoldsView> && !FrameGates<HoldsView&>);

// The call of a generic body with a deduced result makes an instance of the
// body.  The call of this body does not compile, so a concept that reads its
// call stops the build.  A twin states its capture fact before the call, so
// it reads no call of a body that the fact refuses.
struct BrokenCall {
    template <class Value>
    auto operator()(Value& value) const noexcept {
        return value.no_such_member;
    }
};
template <class Body, class Argument>
concept LinearTwinBody = LinearBody<Body> && std::is_invocable_v<Body&&, Argument>;
template <class Body, class Argument>
concept StoringTwinBody = StoringBody<Body> && std::is_invocable_v<Body&&, Argument>;
static_assert(FrameGates<BrokenCall> && !LinearTwinBody<BrokenCall, int&> && !StoringTwinBody<BrokenCall, int&>);
static_assert(LinearTwinBody<HoldsTokenBody, int&> && !LinearTwinBody<HoldsTokenBody, Token&>);
static_assert(StoringTwinBody<KeepsPointer, int&> && !StoringTwinBody<KeepsPointer, Token&>);

// NamesNoArgument holds for an empty pack alone.  MovedOwner holds for a type
// that a forwarding parameter deduces from an rvalue that is not const.
static_assert(NamesNoArgument<> && !NamesNoArgument<int> && !NamesNoArgument<int, PlainBody>);
static_assert(MovedOwner<PlainBody> && !MovedOwner<PlainBody&> && !MovedOwner<PlainBody const>);
static_assert(!MovedOwner<PlainBody const&> && !MovedOwner<PlainBody&&>);

// A door and its gates-alone twin bind to one admitted body, and the compiler
// takes the door, because the constraints of the door contain those of the
// twin through the same concepts.  A body that passes the gates and fails the
// fact of the door binds to the twin alone.
template <class Body>
concept TakesCount = std::is_nothrow_invocable_v<Body&&, int&>;
template <class... Refused, class Body>
    requires NamesNoArgument<Refused...> && FrameGates<Body> && TakesCount<Body>
constexpr int probe_door(Body&& /*body*/) noexcept {
    return 1;
}
template <class... Refused, class Body>
    requires NamesNoArgument<Refused...> && FrameGates<Body>
void probe_door(Body&& /*body*/) = delete("the probe refuses a body that takes no count");
template <class Body>
concept ProbeAdmits = requires(Body body) { probe_door(static_cast<Body&&>(body)); };
struct TakesNothing {
    void operator()() const noexcept {}
};
static_assert(ProbeAdmits<PlainBody> && probe_door(PlainBody{}) == 1);
static_assert(!ProbeAdmits<TakesNothing> && !ProbeAdmits<HoldsTokenBody> && !ProbeAdmits<KeepsPointer>);

}  // namespace detail::door_gates_checks

}  // namespace foundation::core
