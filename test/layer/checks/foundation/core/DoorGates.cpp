// The compile-time checks of foundation/core/DoorGates.h.

#include <foundation/core/DoorGates.h>

#include <foundation/Brand.h>
#include <foundation/Simd.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Frame.h>
#include <foundation/core/List.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/Scan.h>
#include <foundation/core/SlotMap.h>
#include <foundation/core/Sort.h>
#include <foundation/core/Strided.h>
#include <foundation/core/StridedRows.h>
#include <foundation/core/Walk.h>
#include <foundation/os/Directory.h>

#include <cstddef>
#include <meta>
#include <type_traits>
#include <utility>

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

// The doors that call their body many times (RepeatGates).  A body that holds a View by
// value and whose call is not const can keep a View of its own local for its next call,
// so each door refuses it.  Each door takes the correct twin, which holds the same View
// and has a const call, and a body that counts its calls.  The three bodies take one to
// three arguments, and the lists of the doors below give the type of the result.
template <class Result>
[[nodiscard]] constexpr Result give_a_result() noexcept {
    if constexpr (!std::is_void_v<Result>) return Result{};
}
template <class Result>
[[maybe_unused]] auto keep_a_view_for_the_next_call() noexcept {
    return [kept = View<int const>{}](auto&&... /*lent*/) mutable noexcept -> Result {
        kept = View<int const>{};
        return give_a_result<Result>();
    };
}
template <class Result>
[[maybe_unused]] auto count_its_calls() noexcept {
    return [calls = 0](auto&&... /*lent*/) mutable noexcept -> Result {
        ++calls;
        return give_a_result<Result>();
    };
}
template <std::size_t Arguments, class Result>
[[maybe_unused]] auto read_its_view() noexcept {
    View<int const> const start{};
    if constexpr (Arguments == 1) {
        return [seen = start](auto&& /*lent*/) noexcept -> Result {
            static_cast<void>(seen.size());
            return give_a_result<Result>();
        };
    } else if constexpr (Arguments == 2) {
        return [seen = start](auto&& /*first*/, auto&& /*second*/) noexcept -> Result {
            static_cast<void>(seen.size());
            return give_a_result<Result>();
        };
    } else {
        return [seen = start](auto&& /*row*/, auto&& /*out*/, auto&& /*in*/) noexcept -> Result {
            static_cast<void>(seen.size());
            return give_a_result<Result>();
        };
    }
}
template <class Result>
using KeepsItsView = decltype(keep_a_view_for_the_next_call<Result>());
template <class Result>
using CountsItsCalls = decltype(count_its_calls<Result>());
template <std::size_t Arguments, class Result>
using ReadsItsView = decltype(read_its_view<Arguments, Result>());
static_assert(FrameGates<KeepsItsView<void>> && !RepeatGates<KeepsItsView<void>>);
static_assert(StoringRepeatBody<KeepsItsView<void>> && !StoringBody<KeepsItsView<void>>);
static_assert(RepeatGates<CountsItsCalls<void>> && RepeatGates<ReadsItsView<1, void>>);

struct ScratchBrand final {};
struct RowsBrand final {};
struct HandleTag final {};
struct[[= ::foundation::brand::arena_member_brand{}]] MapTag final {};
using Map = SlotMap<int, HandleTag, MapTag>;
using Bytes = ::foundation::simd::vec<unsigned char, 16>;
struct Fields {
    int first = 1;
};
struct Derived : Fields {
    int second = 2;
};

template <class Body>
inline constexpr bool scans_v = requires(View<int const> run, Body body) { find_if(run, std::move(body)); };
template <class Body>
inline constexpr bool searches_by_key_v =
    requires(View<int const> run, Body body) { find_lower_bound_by_key(run, std::move(body), 1); };
template <class Body>
inline constexpr bool sorts_v = requires(Frame run, ViewMut<int, ScratchBrand> room, Body body) {
    sort_stably(std::move(run), std::move(room), std::move(body));
};
template <class Body>
inline constexpr bool sorts_by_network_v =
    requires(ViewMut<int, FrameBrand, 4> run, Body body) { sort_by_network(std::move(run), std::move(body)); };
template <class Body>
inline constexpr bool searches_v =
    requires(View<int const> run, Body body) { find_lower_bound(run, 1, std::move(body)); };
template <class Body>
inline constexpr bool finds_an_equal_v =
    requires(View<int const> run, Body body) { find_equivalent(run, 1, std::move(body)); };
template <class Body>
inline constexpr bool walks_chunks_v =
    requires(Frame run, Body body) { for_each_chunk<4>(std::move(run), std::move(body)); };
template <class Body>
inline constexpr bool walks_chunk_pairs_v = requires(Frame run, View<int const> other, Body body) {
    for_each_chunk_pair<4>(std::move(run), other, std::move(body));
};
template <class Body>
inline constexpr bool walks_registers_v = requires(View<std::byte const> run, Body body) {
    ::foundation::simd::for_each_register_run<Bytes>(run, run, std::move(body));
};
template <class Body>
inline constexpr bool writes_registers_v =
    requires(ViewMut<std::byte, FrameBrand> run, View<std::byte const> other, Body body) {
        ::foundation::simd::for_each_register_run<Bytes>(std::move(run), other, std::move(body));
    };
template <class Body>
inline constexpr bool walks_values_v = requires(Map& map, Map const& read, Body body) {
    map.for_each_value(std::move(body));
    read.for_each_value(std::move(body));
};
template <class Body>
inline constexpr bool walks_fields_v =
    requires(Fields const& object, Body body) { for_each_field(object, std::move(body)); };
template <class Body>
inline constexpr bool walks_bases_v =
    requires(Derived const& object, Body body) { for_each_base(object, std::move(body)); };
template <class Body>
inline constexpr bool walks_a_tensor_v =
    requires(StridedView<int const, 2> view, Body body) { walk(std::move(body), view); };
template <class Body>
inline constexpr bool walks_rows_v = requires(StridedViewMut<int, 2, RowsBrand>& out, StridedView<int const, 2> in,
                                              Body body) { mint_strided_rows(out, std::move(body), in); };
template <class Body>
inline constexpr bool drains_v =
    requires(FixedList<int, 4> list, Body body) { std::move(list).drain(std::move(body)); };
template <class Body>
inline constexpr bool lists_entries_v =
    requires(IO io, Block block, Nondet nondet, ::foundation::os::AbsoluteCText path, Body body) {
        ::foundation::os::for_each_entry(io, block, nondet, path, std::move(body));
    };

static_assert(!scans_v<KeepsItsView<bool>> && scans_v<ReadsItsView<1, bool>> && scans_v<CountsItsCalls<bool>>);
static_assert(!searches_by_key_v<KeepsItsView<int>> && searches_by_key_v<ReadsItsView<1, int>>
              && searches_by_key_v<CountsItsCalls<int>>);
static_assert(!sorts_v<KeepsItsView<bool>> && sorts_v<ReadsItsView<2, bool>> && sorts_v<CountsItsCalls<bool>>);
static_assert(!sorts_by_network_v<KeepsItsView<bool>> && sorts_by_network_v<ReadsItsView<2, bool>>
              && sorts_by_network_v<CountsItsCalls<bool>>);
static_assert(!searches_v<KeepsItsView<bool>> && searches_v<ReadsItsView<2, bool>> && searches_v<CountsItsCalls<bool>>);
static_assert(!finds_an_equal_v<KeepsItsView<bool>> && finds_an_equal_v<ReadsItsView<2, bool>>
              && finds_an_equal_v<CountsItsCalls<bool>>);
static_assert(!walks_chunks_v<KeepsItsView<void>> && walks_chunks_v<ReadsItsView<1, void>>
              && walks_chunks_v<CountsItsCalls<void>>);
static_assert(!walks_chunk_pairs_v<KeepsItsView<void>> && walks_chunk_pairs_v<ReadsItsView<2, void>>
              && walks_chunk_pairs_v<CountsItsCalls<void>>);
static_assert(!walks_registers_v<KeepsItsView<void>> && walks_registers_v<ReadsItsView<2, void>>
              && walks_registers_v<CountsItsCalls<void>>);
static_assert(!writes_registers_v<KeepsItsView<void>> && writes_registers_v<ReadsItsView<2, void>>
              && writes_registers_v<CountsItsCalls<void>>);
static_assert(!walks_values_v<KeepsItsView<void>> && walks_values_v<ReadsItsView<1, void>>
              && walks_values_v<CountsItsCalls<void>>);
static_assert(!walks_fields_v<KeepsItsView<void>> && walks_fields_v<ReadsItsView<1, void>>
              && walks_fields_v<CountsItsCalls<void>>);
static_assert(!walks_bases_v<KeepsItsView<void>> && walks_bases_v<ReadsItsView<1, void>>
              && walks_bases_v<CountsItsCalls<void>>);
static_assert(!walks_a_tensor_v<KeepsItsView<void>> && walks_a_tensor_v<ReadsItsView<1, void>>
              && walks_a_tensor_v<CountsItsCalls<void>>);
static_assert(!walks_rows_v<KeepsItsView<void>> && walks_rows_v<ReadsItsView<3, void>>
              && walks_rows_v<CountsItsCalls<void>>);
static_assert(!drains_v<KeepsItsView<void>> && drains_v<ReadsItsView<1, void>> && drains_v<CountsItsCalls<void>>);
static_assert(!lists_entries_v<KeepsItsView<::foundation::os::Visit>>
              && lists_entries_v<ReadsItsView<1, ::foundation::os::Visit>>
              && lists_entries_v<CountsItsCalls<::foundation::os::Visit>>);

// The const bodies that a caller of another project writes, each with a View by value: a
// pack of parameters, an explicit const object, a template of a final class, two
// templates over a const View, and an explicit conversion beside the call.  Reflection reads
// the const of no template, so each door asks the call with its own arguments
// (ConstCallRival), and it runs the const call (repeat_body_t).
template <class Result>
[[maybe_unused]] auto take_a_pack() noexcept {
    View<int const> const start{};
    return [seen = start](auto&&... /*lent*/) noexcept -> Result {
        static_cast<void>(seen.size());
        return give_a_result<Result>();
    };
}
template <class Result>
[[maybe_unused]] auto take_itself_as_const() noexcept {
    return [seen = View<int const>{}](this auto const& self, auto&&... /*lent*/) noexcept -> Result {
        static_cast<void>(&self);
        return give_a_result<Result>();
    };
}
template <class Result>
struct ReadsAtTheEnd final {
    View<int const> seen{};
    Result operator()(auto&&... /*lent*/) const noexcept { return give_a_result<Result>(); }
};
template <class Result, class Seen>
struct ReadsOneOrMore {
    Seen seen{};
    Result operator()(auto&& /*lent*/) const noexcept { return give_a_result<Result>(); }
    Result operator()(auto&& /*first*/, auto&& /*second*/, auto&&... /*rest*/) const noexcept {
        return give_a_result<Result>();
    }
};
template <class Result>
struct ReadsAndConverts {
    View<int const> seen{};
    Result operator()(auto&&... /*lent*/) const noexcept { return give_a_result<Result>(); }
    explicit operator bool() const noexcept { return seen.size() != 0; }
};
template <class Result, class Door>
consteval bool takes_each_const_body(Door door) {
    return door.template operator()<decltype(take_a_pack<Result>())>()
        && door.template operator()<decltype(take_itself_as_const<Result>())>()
        && door.template operator()<ReadsAtTheEnd<Result>>()
        && door.template operator()<ReadsOneOrMore<Result, View<int const> const>>()
        && door.template operator()<ReadsAndConverts<Result>>();
}
static_assert(takes_each_const_body<bool>([]<class Body> { return scans_v<Body>; }));
static_assert(takes_each_const_body<int>([]<class Body> { return searches_by_key_v<Body>; }));
static_assert(takes_each_const_body<bool>([]<class Body> { return sorts_v<Body> && sorts_by_network_v<Body>; }));
static_assert(takes_each_const_body<bool>([]<class Body> { return searches_v<Body> && finds_an_equal_v<Body>; }));
static_assert(takes_each_const_body<void>([]<class Body> { return walks_chunks_v<Body>; }));
static_assert(takes_each_const_body<void>([]<class Body> { return walks_chunk_pairs_v<Body>; }));
static_assert(takes_each_const_body<void>([]<class Body> { return walks_registers_v<Body>; }));
static_assert(takes_each_const_body<void>([]<class Body> { return writes_registers_v<Body>; }));
static_assert(takes_each_const_body<void>([]<class Body> { return walks_values_v<Body> && drains_v<Body>; }));
static_assert(takes_each_const_body<void>([]<class Body> { return walks_fields_v<Body> && walks_bases_v<Body>; }));
static_assert(takes_each_const_body<void>([]<class Body> { return walks_a_tensor_v<Body> && walks_rows_v<Body>; }));
static_assert(takes_each_const_body<::foundation::os::Visit>([]<class Body> { return lists_entries_v<Body>; }));

// A door runs the const call only where the gate refuses the body as it is, and only when
// that call is the one that the body runs as it is.  A const call that writes a mutable
// View, or a View of the caller, stays refused.
template <class Call>
struct ReadsOneTypeAsConst {
    View<int const> seen{};
    bool operator()(Call /*number*/) const noexcept { return seen.size() != 0; }
};
struct WritesAMutableView {
    mutable View<int const> seen{};
    bool operator()(int const& /*number*/) const noexcept { return false; }
};
struct WritesAViewOfItsCaller {
    View<int const>& seen;
    bool operator()(int const& /*number*/) const noexcept { return false; }
};
template <class Body>
inline constexpr bool runs_as_const_v = std::is_const_v<repeat_body_t<Body, int const&>>;
static_assert(runs_as_const_v<ReadsOneTypeAsConst<int const&>> && runs_as_const_v<ReadsOneTypeAsConst<int>>);
static_assert(runs_as_const_v<ReadsOneTypeAsConst<long>> && scans_v<ReadsOneTypeAsConst<long>>);
static_assert(!runs_as_const_v<CountsItsCalls<bool>> && !runs_as_const_v<KeepsItsView<bool>>);
static_assert(!scans_v<WritesAMutableView> && !scans_v<WritesAViewOfItsCaller>);

// A const call can be another function than the call of the body as it is.  Each body here
// holds a View by value, and a const object of it takes the call of the door.  One forgotten
// const gives a caller such a body, so each door refuses it and runs no call in place of
// the call that the caller means.
struct AnswersForAnotherType {
    View<int const> seen{};
    bool operator()(int const& /*number*/) noexcept { return seen.size() != 0; }
    bool operator()(bool /*is_set*/) const noexcept { return true; }
};
struct CountsOnlyForWriting {
    View<int const> seen{};
    int& calls;
    bool operator()(int const& /*number*/) noexcept { return ++calls == 3; }
    bool operator()(int const& /*number*/) const noexcept { return seen.size() != 0; }
};
struct CallsATemplateForWriting {
    View<int const> seen{};
    bool operator()(auto const& /*number*/) noexcept { return seen.size() != 0; }
    bool operator()(long /*number*/) const noexcept { return true; }
};
struct WritesInItsBase {
    View<int const> seen{};
    bool operator()(int const& /*number*/) noexcept { return seen.size() != 0; }
};
struct TakesTheCallOfItsBase : WritesInItsBase {
    using WritesInItsBase::operator();
    bool operator()(long /*number*/) const noexcept { return true; }
};
// A conversion that is not const can give a pointer to a function, which a call then runs.
// The question reads no result type of a conversion, so each such conversion counts.
struct ConvertsForWriting {
    View<int const> seen{};
    bool operator()(long /*number*/) const noexcept { return true; }
    operator bool() noexcept { return seen.size() != 0; }
};
static_assert(!runs_as_const_v<AnswersForAnotherType> && !scans_v<AnswersForAnotherType>);
static_assert(!runs_as_const_v<CountsOnlyForWriting> && !scans_v<CountsOnlyForWriting>);
static_assert(!runs_as_const_v<CallsATemplateForWriting> && !scans_v<CallsATemplateForWriting>);
static_assert(!runs_as_const_v<TakesTheCallOfItsBase> && !scans_v<TakesTheCallOfItsBase>);
static_assert(!runs_as_const_v<ConvertsForWriting> && !scans_v<ConvertsForWriting>);
struct CountsTheFieldsOfEachType {
    View<int const> seen{};
    int& ints;
    int& doubles;
    void operator()(int const& /*field*/) noexcept { ++ints; }
    void operator()(double const& /*field*/) const noexcept { ++doubles; }
};
static_assert(!walks_fields_v<CountsTheFieldsOfEachType>);

// A lambda that takes itself for writing, such as a cursor, stops no build: the question
// makes no instance of its body for a const object, and the door refuses it with its reason.
[[maybe_unused]] inline auto move_a_cursor() noexcept {
    return [seen = View<int const>{}, at = 0](this auto& self, int const& number) noexcept {
        static_cast<void>(&self);
        return ++at == number && seen.size() == 0;
    };
}
[[maybe_unused]] inline auto move_a_cursor_of_each_kind() noexcept {
    return [seen = View<int const>{}, at = 0](this auto&& self, auto&&... /*numbers*/) noexcept {
        static_cast<void>(&self);
        return ++at == 3 && seen.size() == 0;
    };
}
static_assert(!scans_v<decltype(move_a_cursor())> && !scans_v<decltype(move_a_cursor_of_each_kind())>);
static_assert(StoringRepeatBody<decltype(move_a_cursor()), int const&>);

// No question tells which call runs when a class has a call template beside a second call
// or beside an implicit conversion, so each door refuses such a class with a View.  A body
// here can run one call as it is and another one as const: two templates that take their
// own object and name its class, a template beside a conversion, which could give a function,
// and a template of a final class that takes its own object.
struct NamesItsOwnClass {
    View<int const> seen{};
    template <class Self>
        requires std::same_as<Self, NamesItsOwnClass>
    bool operator()(this Self& self, int const& /*number*/) noexcept {
        return self.seen.size() != 0;
    }
    template <class Self>
        requires std::same_as<Self, NamesItsOwnClass const>
    bool operator()(this Self& /*self*/, int const& /*number*/) noexcept {
        return true;
    }
};
struct ConvertsBesideATemplate final {
    View<int const> seen{};
    bool operator()(auto const& /*number*/) const noexcept { return true; }
    operator bool() const noexcept { return seen.size() != 0; }
};
struct TakesItselfAtTheEnd final {
    View<int const> seen{};
    bool operator()(this auto& self, int const& /*number*/) noexcept { return self.seen.size() != 0; }
};
static_assert(!runs_as_const_v<NamesItsOwnClass> && !scans_v<NamesItsOwnClass>);
static_assert(!runs_as_const_v<ConvertsBesideATemplate> && !scans_v<ConvertsBesideATemplate>);
static_assert(!runs_as_const_v<TakesItselfAtTheEnd> && !scans_v<TakesItselfAtTheEnd>);
// A class with no name has the shape of a lambda, and it can have a second call.  The scan
// would run that one, so the const call before it says nothing.
struct HoldsAPredicateWithNoName {
    struct {
        View<int const> seen{};
        bool operator()(int const& /*number*/) const noexcept { return true; }
        bool operator()(int const& /*number*/) noexcept { return seen.size() != 0; }
    } finds{};
};
static_assert(!scans_v<decltype(HoldsAPredicateWithNoName::finds)>);
// Two const templates meet the same answer.  A const View in the class is the cure, as the
// const bodies above show, and so is a lambda that captures the body and calls it.
using TwoTemplates = ReadsOneOrMore<bool, View<int const>>;
[[maybe_unused]] inline auto wrap_a_body(TwoTemplates body) noexcept {
    return [body](int const& number) noexcept { return body(number); };
}
static_assert(!scans_v<TwoTemplates> && scans_v<ReadsOneOrMore<bool, View<int const> const>>);
static_assert(scans_v<decltype(wrap_a_body(TwoTemplates{}))>);

// The doors that call a const function for each element: a walk, a chain, a map and a fill
// of a list, a search that moves an element, and a combine of a tree and of a scan.  A
// const call still writes a mutable View, and the next call reads it, so each door
// refuses such a function (RepeatGates of a const type).  Each door takes a function that
// only reads its View, and one that writes an object of its caller with no borrow slot.
template <class Result>
struct WritesItsMutableView {
    mutable View<int const> kept{};
    constexpr Result operator()(auto&&... /*lent*/) const noexcept {
        kept = View<int const>{};
        return give_a_result<Result>();
    }
};
template <class Result>
struct CountsForItsCaller {
    int& count;
    constexpr Result operator()(auto&&... /*lent*/) const noexcept {
        ++count;
        return give_a_result<Result>();
    }
};
inline constexpr auto add_two = [](int sum, int value) noexcept { return sum + value; };
template <class Body>
inline constexpr bool maps_a_walk_v =
    requires(View<int const> run, Body body) { run.walk().map(std::move(body)).fold(0, add_two); };
template <class Body>
inline constexpr bool filters_a_walk_v =
    requires(View<int const> run, Body body) { run.walk().filter(std::move(body)).count(); };
template <class Body>
inline constexpr bool folds_a_walk_v =
    requires(View<int const> run, Body body) { run.walk().fold(0, std::move(body)); };
template <class Body>
inline constexpr bool tests_a_walk_v = requires(View<int const> run, Body body, Body second) {
    run.walk().any_of(std::move(body));
    run.walk().all_of(std::move(second));
};
template <class Body>
inline constexpr bool walks_a_chain_v = requires(Option<int> first, Body body) { walk_chain(first, std::move(body)); };
template <class Body>
inline constexpr bool maps_a_list_v = requires(FixedList<int, 4> list, Body body) { map_list(std::move(list), body); };
template <class Body>
inline constexpr bool tries_to_map_a_list_v =
    requires(FixedList<int, 4> list, Body body) { try_map_list(std::move(list), body); };
template <class Body>
inline constexpr bool fills_a_list_v = requires(Body body) { fill_list<4>(body); };
template <class Body>
inline constexpr bool moves_to_the_back_v =
    requires(FixedList<int, 4>& list, Body body) { list.move_to_back_if(body); };
template <class Body>
inline constexpr bool reduces_v = requires(View<int const> run, Body body) { reduce_by_tree(run, std::move(body)); };
template <class Body>
inline constexpr bool scans_a_run_v =
    requires(View<int const> run, Frame out, Body body) { scan_inclusive(run, std::move(out), std::move(body)); };
template <class Result, class Door>
consteval bool refuses_only_the_memory(Door door) {
    return !door.template operator()<WritesItsMutableView<Result>>()
        && door.template operator()<ReadsAtTheEnd<Result>>() && door.template operator()<CountsForItsCaller<Result>>();
}
static_assert(refuses_only_the_memory<int>([]<class Body> { return maps_a_walk_v<Body>; }));
static_assert(refuses_only_the_memory<bool>([]<class Body> { return filters_a_walk_v<Body>; }));
static_assert(refuses_only_the_memory<int>([]<class Body> { return folds_a_walk_v<Body>; }));
static_assert(refuses_only_the_memory<bool>([]<class Body> { return tests_a_walk_v<Body>; }));
static_assert(refuses_only_the_memory<Option<int>>([]<class Body> { return walks_a_chain_v<Body>; }));
static_assert(refuses_only_the_memory<int>([]<class Body> { return maps_a_list_v<Body>; }));
static_assert(refuses_only_the_memory<Result<int, Unit>>([]<class Body> { return tries_to_map_a_list_v<Body>; }));
static_assert(refuses_only_the_memory<Option<int>>([]<class Body> { return fills_a_list_v<Body>; }));
static_assert(refuses_only_the_memory<bool>([]<class Body> { return moves_to_the_back_v<Body>; }));
static_assert(refuses_only_the_memory<int>([]<class Body> { return reduces_v<Body>; }));
static_assert(refuses_only_the_memory<int>([]<class Body> { return scans_a_run_v<Body>; }));

}  // namespace detail::door_gates_checks

}  // namespace foundation::core
