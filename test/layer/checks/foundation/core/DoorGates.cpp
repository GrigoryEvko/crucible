// The compile-time checks of foundation/core/DoorGates.h.

#include <foundation/core/DoorGates.h>

#include <foundation/Brand.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <meta>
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

// ArmsHoldNoLinearValue holds when no arm of the pack holds a linear value by
// value.  An empty pack holds none.
static_assert(ArmsHoldNoLinearValue<> && ArmsHoldNoLinearValue<PlainBody>);
static_assert(ArmsHoldNoLinearValue<PlainBody, ReadsToken> && ArmsHoldNoLinearValue<KeepsPointer, PlainBody&&>);
static_assert(!ArmsHoldNoLinearValue<HoldsTokenBody> && !ArmsHoldNoLinearValue<PlainBody, HoldsTokenBody>);
static_assert(!ArmsHoldNoLinearValue<HoldsHolderBody, PlainBody> && !ArmsHoldNoLinearValue<HoldsTokenKeepsPointer>);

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

// The twins of a frame door of a ViewMut (foundation/core/Region.h) state a
// concept of this header and then the call with the ViewMut.  Each body of
// the frame gets one verdict: the door admits it, or one twin binds to it.
struct FrameBrand final {};
using Frame = ViewMut<int, FrameBrand>;
struct PlainFrameBody {
    void operator()(Frame frame) const noexcept;
};
struct GivesViewFrameBody {
    View<int const> operator()(Frame frame) const noexcept;
};
struct HoldsTokenFrameBody {
    Token held;
    void operator()(Frame frame) const noexcept;
};
struct KeepsPointerFrameBody {
    int*& slot;
    void operator()(Frame frame) const noexcept;
};
struct BrokenFrameCall {
    template <class Run>
    auto operator()(Run run) const noexcept {
        return run.no_such_member;
    }
};
static_assert(FrameBody<PlainFrameBody, int, FrameBrand> && !RefusedFrameBody<PlainFrameBody, int, FrameBrand>);
static_assert(!LinearFrameBody<PlainFrameBody, int, FrameBrand> && !StoringFrameBody<PlainFrameBody, int, FrameBrand>);
static_assert(RefusedFrameBody<GivesViewFrameBody, int, FrameBrand> && !FrameBody<GivesViewFrameBody, int, FrameBrand>);
static_assert(LinearFrameBody<HoldsTokenFrameBody, int, FrameBrand>
              && !StoringFrameBody<HoldsTokenFrameBody, int, FrameBrand>
              && !RefusedFrameBody<HoldsTokenFrameBody, int, FrameBrand>);
static_assert(StoringFrameBody<KeepsPointerFrameBody, int, FrameBrand>
              && !LinearFrameBody<KeepsPointerFrameBody, int, FrameBrand>
              && !RefusedFrameBody<KeepsPointerFrameBody, int, FrameBrand>);
// A store body that takes no ViewMut binds to no store twin, which states the
// call.  The linear twin tests no call, as the twin of call_lent does, so a
// linear body binds to it also when it takes no ViewMut.
static_assert(LinearFrameBody<HoldsTokenBody, int, FrameBrand> && !StoringFrameBody<KeepsPointer, int, FrameBrand>);
// The linear twin and the store twin read no call of a body that passes the
// gates: the call of BrokenFrameCall stops the build.
static_assert(!LinearFrameBody<BrokenFrameCall, int, FrameBrand>
              && !StoringFrameBody<BrokenFrameCall, int, FrameBrand>);

// The three twin concepts of a frame of a ViewMut give the verdict of the
// conjuncts that each one stated before it took the names of this header.
// The linear twin states the linear value alone, as the twin of call_lent
// does.
template <class Body>
concept SpelledRefusedFrameBody =
    std::is_nothrow_invocable_v<Body&&, Frame> && (!FrameResult<body_result_t<Body&&, Frame>, FrameBrand>)
    && ::foundation::linear::HoldsNoLinearValue<Body> && StoresNoBorrowOutside<Body>;
template <class Body>
concept SpelledStoringFrameBody = (!StoresNoBorrowOutside<Body>)
                               && ::foundation::linear::HoldsNoLinearValue<Body> && std::is_invocable_v<Body&&, Frame>;
template <class Body>
concept SpelledLinearFrameBody = !::foundation::linear::HoldsNoLinearValue<Body>;
template <class Body>
inline constexpr bool keeps_frame_verdicts_v = RefusedFrameBody<Body, int, FrameBrand> == SpelledRefusedFrameBody<Body>
                                            && StoringFrameBody<Body, int, FrameBrand> == SpelledStoringFrameBody<Body>
                                            && LinearFrameBody<Body, int, FrameBrand> == SpelledLinearFrameBody<Body>;
static_assert(keeps_frame_verdicts_v<PlainFrameBody> && keeps_frame_verdicts_v<GivesViewFrameBody>);
static_assert(keeps_frame_verdicts_v<HoldsTokenFrameBody> && keeps_frame_verdicts_v<KeepsPointerFrameBody>);
static_assert(keeps_frame_verdicts_v<PlainBody> && keeps_frame_verdicts_v<HoldsTokenBody>);
static_assert(keeps_frame_verdicts_v<KeepsPointer> && keeps_frame_verdicts_v<HoldsView&>);

// The element door of a holder (KeyedElementBody of foundation/core/Array.h)
// states the gates of a keyed frame body after its call and its result, and
// the linear twin of an element door states LinearBody before its call.  Each of the two concepts gives the
// verdict of the conjuncts that it stated before it took the names of this
// header.
struct KeyBrand final {};
struct ReachesKey {
    LoanKey<KeyBrand>& key;
    void operator()(int& value) const noexcept;
};
template <class Body>
concept SpelledKeyedElementBody =
    std::is_nothrow_invocable_v<Body&&, int&>
    && (std::is_void_v<body_result_t<Body&&, int&>>
        || (HoldsNoBorrow<body_result_t<Body&&, int&>> && RecordElement<std::remove_cv_t<body_result_t<Body&&, int&>>>))
    && ReachesNoLoanKey<Body, KeyBrand> && ReachesNoLoanKey<int, KeyBrand>
    && ::foundation::linear::HoldsNoLinearValue<Body> && StoresNoBorrowOutside<Body>;
template <class Body>
concept SpelledLinearElementBody =
    (!::foundation::linear::HoldsNoLinearValue<Body>) && std::is_invocable_v<Body&&, int&>;
template <class Body>
inline constexpr bool keeps_element_verdicts_v = KeyedElementBody<Body, int, KeyBrand> == SpelledKeyedElementBody<Body>
                                              && LinearElementBody<Body, int> == SpelledLinearElementBody<Body>;
static_assert(keeps_element_verdicts_v<PlainBody> && keeps_element_verdicts_v<ReadsToken>);
static_assert(keeps_element_verdicts_v<KeepsPointer> && keeps_element_verdicts_v<HoldsTokenBody>);
static_assert(keeps_element_verdicts_v<HoldsHolderBody> && keeps_element_verdicts_v<HoldsTokenKeepsPointer>);
static_assert(keeps_element_verdicts_v<ReachesKey> && keeps_element_verdicts_v<PlainFrameBody>);
static_assert(KeyedElementBody<PlainBody, int, KeyBrand> && KeyedElementBody<ReadsToken, int, KeyBrand>);
static_assert(!KeyedElementBody<ReachesKey, int, KeyBrand> && !KeyedElementBody<KeepsPointer, int, KeyBrand>);
static_assert(!KeyedElementBody<HoldsTokenBody, int, KeyBrand> && !KeyedElementBody<PlainFrameBody, int, KeyBrand>);
static_assert(LinearElementBody<HoldsTokenBody, int> && !LinearElementBody<PlainBody, int>);
// The linear twin of an element door reads no call of a body that holds no
// linear value.
static_assert(!LinearElementBody<BrokenCall, int>);

// The mint of a branded scope (foundation/core/Branded.h) states FrameGates
// after the call of its body, where it spelled the two gates.  The concept
// gives the verdict of the conjuncts as they stood before.
struct ScopeBrand final {};
using Scope = BrandedView<int, ScopeBrand>;
struct CountsScope {
    std::size_t operator()(Scope scope) const noexcept;
};
struct GivesNothingScope {
    void operator()(Scope scope) const noexcept;
};
struct GivesScope {
    Scope operator()(Scope scope) const noexcept;
};
struct HoldsTokenScope {
    Token held;
    std::size_t operator()(Scope scope) const noexcept;
};
struct KeepsPointerScope {
    int*& slot;
    std::size_t operator()(Scope scope) const noexcept;
};
template <class Body>
concept SpelledCanMintBrandedScope =
    ::foundation::brand::IsBrand<ScopeBrand> && std::is_nothrow_invocable_v<Body&&, Scope>
    && ::foundation::linear::HoldsNoLinearValue<Body> && StoresNoBorrowOutside<Body>
    && !std::is_void_v<std::invoke_result_t<Body&&, Scope>>
    && !names_brand(^^std::invoke_result_t<Body&&, Scope>, ^^ScopeBrand);
template <class Body>
inline constexpr bool keeps_scope_verdict_v =
    CanMintBrandedScope<int, Body, ScopeBrand> == SpelledCanMintBrandedScope<Body>;
static_assert(keeps_scope_verdict_v<CountsScope> && keeps_scope_verdict_v<GivesNothingScope>);
static_assert(keeps_scope_verdict_v<GivesScope> && keeps_scope_verdict_v<HoldsTokenScope>);
static_assert(keeps_scope_verdict_v<KeepsPointerScope> && keeps_scope_verdict_v<PlainBody>);
static_assert(CanMintBrandedScope<int, CountsScope, ScopeBrand> && !CanMintBrandedScope<int, GivesScope, ScopeBrand>);
static_assert(!CanMintBrandedScope<int, GivesNothingScope, ScopeBrand>
              && !CanMintBrandedScope<int, HoldsTokenScope, ScopeBrand>
              && !CanMintBrandedScope<int, KeepsPointerScope, ScopeBrand>);
// The two twins of the mint state LinearBody or StoringBody and then the call
// with the view of the scope.  Each binds to its own bodies, a body with the
// two faults is linear alone, and no one reads the call of a body that passes
// the gates.
static_assert(LinearTwinBody<HoldsTokenScope, Scope> && !StoringTwinBody<HoldsTokenScope, Scope>);
static_assert(StoringTwinBody<KeepsPointerScope, Scope> && !LinearTwinBody<KeepsPointerScope, Scope>);
static_assert(!LinearTwinBody<CountsScope, Scope> && !StoringTwinBody<CountsScope, Scope>);
static_assert(!LinearTwinBody<BrokenFrameCall, Scope> && !StoringTwinBody<BrokenFrameCall, Scope>);

// The linear twin of with_epoch (foundation/alloc/EpochArena.h) states
// LinearBody and then the call with the Epoch.  It binds to a body that holds a
// token and takes the Epoch, and it reads no call of a body that holds no
// linear value.
struct EpochOwner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Member final {
        static consteval ByteCount epoch_budget() noexcept { return ByteCount{4096}; }
    };
    ::foundation::alloc::EpochArena<Member> arena =
        ::foundation::alloc::mint_epoch_arena<Member>(Quantity<unit::Byte, std::size_t>{4096});
};
using OwnerEpoch = ::foundation::alloc::Epoch<::foundation::alloc::EpochOf<EpochOwner::Member>>;
struct PlainEpochBody {
    void operator()(OwnerEpoch& epoch) const noexcept;
};
struct HoldsTokenEpochBody {
    Token held;
    void operator()(OwnerEpoch& epoch) const noexcept;
};
static_assert(LinearTwinBody<HoldsTokenEpochBody, OwnerEpoch&> && !LinearTwinBody<PlainEpochBody, OwnerEpoch&>);
static_assert(!LinearTwinBody<HoldsTokenBody, OwnerEpoch&> && !LinearTwinBody<BrokenCall, OwnerEpoch&>);

// NamesNoArgument holds for an empty pack alone.  MovedOwner holds for a type
// that a forwarding parameter deduces from an rvalue that is not const.
static_assert(NamesNoArgument<> && !NamesNoArgument<int> && !NamesNoArgument<int, PlainBody>);
static_assert(MovedOwner<PlainBody> && !MovedOwner<PlainBody&> && !MovedOwner<PlainBody const>);
static_assert(!MovedOwner<PlainBody const&> && !MovedOwner<PlainBody&&>);

// A door and its gates-alone twin bind to one admitted body, and the compiler
// takes the door, because the constraints of the door contain those of the
// twin through the same concepts.  With a bare test in place of a concept the
// call has two best candidates and does not compile.  A body that passes the
// gates and fails the fact of the door binds to the twin alone.  The twin of
// this probe gives 2 in place of a deleted definition, so the check reads
// which candidate the compiler takes.
template <class Body>
concept TakesCount = std::is_nothrow_invocable_v<Body&&, int&>;
template <class... Refused, class Body>
    requires NamesNoArgument<Refused...> && FrameGates<Body> && TakesCount<Body>
[[nodiscard]] constexpr int probe_door(Body&& /*body*/) noexcept {
    return 1;
}
template <class... Refused, class Body>
    requires NamesNoArgument<Refused...> && FrameGates<Body>
[[nodiscard]] constexpr int probe_door(Body&& /*body*/) noexcept {
    return 2;
}
struct TakesNothing {
    void operator()() const noexcept {}
};
static_assert(probe_door(PlainBody{}) == 1 && probe_door(TakesNothing{}) == 2);

}  // namespace detail::door_gates_checks

}  // namespace foundation::core
