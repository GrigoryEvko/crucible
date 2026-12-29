// The compile-time checks of foundation/Linear.h.

#include <foundation/Linear.h>

#include <foundation/ByteSeal.h>
#include <foundation/Pinned.h>
#include <foundation/reflect/Annotation.h>

#include <type_traits>

namespace foundation::linear {

namespace linear_checks {

// A linear class of the shape that the trait asks for: a seal member, a
// trivial move constructor, a move assignment that is not trivial, and a
// trivial destructor.
struct[[= linear{}]] Token {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    constexpr Token() noexcept = default;
    Token(const Token&) = delete("a linear token has one owner");
    Token& operator=(const Token&) = delete("a linear token has one owner");
    constexpr Token(Token&&) noexcept = default;
    constexpr Token& operator=(Token&&) noexcept { return *this; }
    ~Token() = default;
};

struct HoldsToken {
    Token token;
    int count = 0;
};

struct DerivedFromToken : Token {};

// Two holders that cannot move: the end of the first one is a door, and the
// end of the part of the second one is a door.
struct[[= scope_end_door{}]] PinnedHolder : ::foundation::Pinned<PinnedHolder> {
    Token token;
};

struct[[= linear{}]][[= scope_end_door{}]] EndedToken {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    constexpr EndedToken() noexcept = default;
    EndedToken(const EndedToken&) = delete("a linear token has one owner");
    EndedToken& operator=(const EndedToken&) = delete("a linear token has one owner");
    constexpr EndedToken(EndedToken&&) noexcept = default;
    constexpr EndedToken& operator=(EndedToken&&) noexcept { return *this; }
    ~EndedToken() = default;
};

struct HoldsEndedToken : ::foundation::Pinned<HoldsEndedToken> {
    EndedToken token;
};

// A linear class whose destructor is a door.  The trait reads no destructor,
// so the end of the class and the end of it as a part are no door.
struct[[= linear{}]] DoorDestructorToken {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    constexpr DoorDestructorToken() noexcept = default;
    DoorDestructorToken(const DoorDestructorToken&) = delete("a linear token has one owner");
    DoorDestructorToken& operator=(const DoorDestructorToken&) = delete("a linear token has one owner");
    constexpr DoorDestructorToken(DoorDestructorToken&&) noexcept = default;
    constexpr DoorDestructorToken& operator=(DoorDestructorToken&&) noexcept { return *this; }
    [[= detach_door{}]] ~DoorDestructorToken() {}
};

// A holder whose copy is a constructor that the instance does not satisfy.
template <class Held>
struct ConstrainedCopy {
    Held held{};
    ConstrainedCopy() = default;
    ConstrainedCopy(ConstrainedCopy&&) noexcept = default;
    ConstrainedCopy(const ConstrainedCopy& other) noexcept
        requires std::is_copy_constructible_v<Held>
        : held{other.held} {}
};

struct HoldsReference {
    Token& token;
};

template <bool IsLinear>
struct[[= linear_when<IsLinear>]] Conditional {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    constexpr Conditional() noexcept = default;
    Conditional(const Conditional&) = delete("a linear token has one owner");
    constexpr Conditional(Conditional&&) noexcept = default;
    constexpr Conditional& operator=(Conditional&&) noexcept { return *this; }
    ~Conditional() = default;
};

[[= drop_door{}]] constexpr void end_token(Token&& token) noexcept { static_cast<void>(token); }

// The type of a closure that captures a token by value, with no object: an
// object of static storage duration that holds a token is the kind
// static-linear of the rule must-consume.
using CapturesToken = decltype([token = Token{}] { static_cast<void>(token); });

// A linear class with a number, so a check reads which value an object holds.
// Its move leaves zero in the source.
struct[[= linear{}]] Numbered {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    int number = 0;
    constexpr explicit Numbered(int value) noexcept : number{value} {}
    Numbered(const Numbered&) = delete("a linear token has one owner");
    Numbered& operator=(const Numbered&) = delete("a linear token has one owner");
    constexpr Numbered(Numbered&& other) noexcept : number{other.number} { other.number = 0; }
    constexpr Numbered& operator=(Numbered&& other) noexcept {
        number = other.number;
        other.number = 0;
        return *this;
    }
    ~Numbered() = default;
};

// A class that marks its own end and holds a token by value.
struct[[= linear{}]] MarkedHolder {
    Token token;
};

// A sum of a token, such as an Option of a token: it marks no end of its own.
struct[[= linear{}]][[= sum{}]] TokenSum {
    Token token;
};

// Classes that mark their own end and hold a sum of a token as a data member,
// and a class that is linear by its parts.
struct[[= linear{}]] SumHolder {
    TokenSum held;
};
struct[[= linear{}]] PartsHolder {
    HoldsToken held;
};

// A context and a key that a body of the once door takes by reference.
struct OnceContext {
    int base = 0;
};
struct OnceKey {
    int uses = 0;
};

}  // namespace linear_checks

namespace lc = linear_checks;

// The shape of a linear class, which keeps the call ABI of the class.
static_assert(is_linear_v<lc::Token>);
static_assert(is_marked_linear(^^lc::Token));
static_assert(has_linear_shape(^^lc::Token));
static_assert(!std::is_trivially_copyable_v<lc::Token>);
static_assert(std::is_trivially_move_constructible_v<lc::Token>);
static_assert(!std::is_trivially_move_assignable_v<lc::Token>);
static_assert(std::is_trivially_destructible_v<lc::Token>);
static_assert(std::is_empty_v<lc::Token> && sizeof(lc::Token) == 1);

// The trait reads the type with its cv-qualifiers and its reference removed.
static_assert(is_linear_v<lc::Token const&>);
static_assert(is_linear_v<lc::Token&&>);
static_assert(!is_linear_v<int>);
static_assert(!is_linear_v<int*>);

// A class that can move is linear by a base or a member that it holds by
// value, and an array is linear by its element.  The mark stays on the
// class that carries it.  The rule proof-routes refuses a union that holds
// a sealed class, so this file declares no such union.
static_assert(is_linear_v<lc::HoldsToken>);
static_assert(!is_marked_linear(^^lc::HoldsToken));
static_assert(is_linear_v<lc::DerivedFromToken>);
static_assert(is_linear_v<lc::Token[3]>);

// A class that cannot move is not linear by its members.  Its end, or the end
// of each linear part, is a door, or the trait refuses the class (the
// fixtures neg_linear_pinned_holder_*).
static_assert(!std::is_move_constructible_v<lc::PinnedHolder>);
static_assert(!is_linear_v<lc::PinnedHolder> && !is_linear_v<lc::HoldsEndedToken>);
static_assert(has_scope_door(^^lc::PinnedHolder) && has_scope_door(^^lc::EndedToken));
static_assert(!has_scope_door(^^lc::Token) && !has_scope_door(^^lc::HoldsEndedToken));
static_assert(ends_at_scope_door(^^lc::EndedToken) && ends_at_scope_door(^^lc::EndedToken[2]));
static_assert(!ends_at_scope_door(^^lc::Token) && !ends_at_scope_door(^^lc::HoldsToken));
static_assert(!has_scope_door(^^lc::DoorDestructorToken) && !ends_at_scope_door(^^lc::DoorDestructorToken));

// A holder of a linear part that can copy stops the build (the fixtures
// neg_linear_copyable_holder_*).  The traits read the constraints of the
// instance, so a copy that the instance does not satisfy is no copy.
static_assert(is_linear_v<lc::ConstrainedCopy<lc::Token>> && !has_live_copy(^^lc::ConstrainedCopy<lc::Token>));
static_assert(!is_linear_v<lc::ConstrainedCopy<int>> && has_live_copy(^^lc::ConstrainedCopy<int>));

// A class of the standard library that holds a linear part stops the build
// (the fixtures neg_linear_library_holder_*).  A class of the library with no
// linear part is no holder.
static_assert(is_class_of_the_library(^^std::true_type) && !is_class_of_the_library(^^lc::ConstrainedCopy<int>));
static_assert(!is_linear_v<std::integral_constant<int, 1>>);

// A reference holds no value.  The checks of foundation/reflect/TypeComponents.h
// hold the pointer, which the walk reads as a part that is not held by value.
static_assert(!is_linear_v<lc::HoldsReference>);

// A class template marks only the instances whose condition is true.
static_assert(is_linear_v<lc::Conditional<true>>);
static_assert(!is_linear_v<lc::Conditional<false>>);
static_assert(::foundation::reflect::carries_annotation(^^lc::Conditional<false>, ^^not_linear));
static_assert(!::foundation::reflect::carries_annotation(^^lc::Conditional<false>, ^^linear));

// A function carries the annotation of its door.
static_assert(::foundation::reflect::carries_annotation(^^lc::end_token, ^^drop_door));
static_assert(!::foundation::reflect::carries_annotation(^^lc::end_token, ^^detach_door));

// A closure that holds a linear value by copy is linear: the sixth GCC
// patch shows the field of the capture, and the trait reads it as a member.
static_assert(is_linear_v<lc::CapturesToken>);

// The drop door takes a linear value as an rvalue only.
static_assert(LinearValue<lc::Token>);
static_assert(!LinearValue<lc::Token&>);
static_assert(!LinearValue<lc::Token const>);
static_assert(!LinearValue<int>);
static_assert([] {
    lc::Token token;
    drop(static_cast<lc::Token&&>(token));
    return true;
}());
// The probe of one call of the drop door.  Its trailing return type makes a
// call that the door refuses a substitution failure.
inline constexpr auto drop_probe = [](auto&& value) -> decltype(drop(static_cast<decltype(value)&&>(value))) {};
static_assert(std::is_invocable_v<decltype(drop_probe), lc::Token&&>);
static_assert(!std::is_invocable_v<decltype(drop_probe), lc::Token&>);
static_assert(!std::is_invocable_v<decltype(drop_probe), int&&>);

// A class states its own end when it marks its own end and each linear value
// that it holds by value states its own end too.  A sum states none, so the
// drop door refuses a class that holds one, and a class that holds a class
// that is linear only by its parts.
static_assert(states_own_end(^^lc::Token) && states_own_end(^^lc::MarkedHolder));
static_assert(!marks_own_end(^^lc::TokenSum) && !states_own_end(^^lc::TokenSum));
static_assert(marks_own_end(^^lc::SumHolder) && !states_own_end(^^lc::SumHolder));
static_assert(marks_own_end(^^lc::PartsHolder) && !states_own_end(^^lc::PartsHolder));
static_assert(std::is_invocable_v<decltype(drop_probe), lc::MarkedHolder&&>);
static_assert(!std::is_invocable_v<decltype(drop_probe), lc::SumHolder&&>);
static_assert(!std::is_invocable_v<decltype(drop_probe), lc::HoldsToken&&>);

// The exchange door gives the old value back and leaves the replacement in
// the slot, so the slot holds a live value after the call.
static_assert([] {
    lc::Numbered slot{1};
    lc::Numbered old = exchange(slot, lc::Numbered{2});
    bool const is_exchanged = old.number == 1 && slot.number == 2;
    drop(static_cast<lc::Numbered&&>(old));
    drop(static_cast<lc::Numbered&&>(slot));
    return is_exchanged;
}());
// The probe of one call of the exchange door.  The slot is an lvalue of a
// linear class, and the replacement is a value that the caller gives up.
inline constexpr auto exchange_probe = [](auto&& slot, auto&& replacement)
    -> decltype(exchange(static_cast<decltype(slot)&&>(slot), static_cast<decltype(replacement)&&>(replacement))) {};
static_assert(std::is_invocable_v<decltype(exchange_probe), lc::Numbered&, lc::Numbered&&>);
static_assert(!std::is_invocable_v<decltype(exchange_probe), lc::Numbered&&, lc::Numbered&&>);
static_assert(!std::is_invocable_v<decltype(exchange_probe), lc::Numbered&, lc::Numbered&>);
static_assert(!std::is_invocable_v<decltype(exchange_probe), int&, int&&>);

// The once door owns the closure and calls it one time, and its result is the
// result of that call.  A closure that moves its linear capture out goes
// through it.
static_assert(call_once([value = 7]() noexcept { return value + 1; }) == 8);
static_assert([] {
    lc::Token token;
    call_once([held = static_cast<lc::Token&&>(token)]() mutable noexcept { drop(static_cast<lc::Token&&>(held)); });
    return true;
}());
// The door forwards its arguments to the one call: a context by a reference
// to const and a key by a reference that the body writes.
static_assert([] {
    lc::OnceContext const context{40};
    lc::OnceKey key{};
    int const result = call_once(
        [extra = 2](lc::OnceContext const& held_context, lc::OnceKey& held_key) noexcept {
            ++held_key.uses;
            return held_context.base + extra;
        },
        context, key);
    return result == 42 && key.uses == 1;
}());
// The probe of one call of the once door.  It takes a closure as an rvalue
// only, so a named closure stays with no second name that can call it again.
inline constexpr auto once_probe =
    [](auto&& closure) -> decltype(call_once(static_cast<decltype(closure)&&>(closure))) {};
using GiveOne = decltype([]() noexcept { return 1; });
static_assert(std::is_invocable_v<decltype(once_probe), GiveOne&&>);
static_assert(!std::is_invocable_v<decltype(once_probe), GiveOne&>);
static_assert(!std::is_invocable_v<decltype(once_probe), GiveOne const&&>);
static_assert(!std::is_invocable_v<decltype(once_probe), int&&>);
// The door throws nothing for a closure that throws nothing, also one that
// states no noexcept, and the test agrees with the trait it replaces.
using GiveTwo = decltype([] { return 2; });
using MayThrow = decltype([]() noexcept(false) { return 3; });
static_assert(OnceNothrowClosure<GiveOne> && !OnceNothrowClosure<GiveTwo> && !OnceNothrowClosure<MayThrow>);
static_assert(OnceNothrowClosure<GiveOne> == std::is_nothrow_invocable_v<GiveOne&&>
              && OnceNothrowClosure<GiveTwo> == std::is_nothrow_invocable_v<GiveTwo&&>);
static_assert(noexcept(call_once(GiveOne{})));
// The door refuses arguments that the closure does not take.
inline constexpr auto once_with_probe = [](auto&& closure, auto&& argument)
    -> decltype(call_once(static_cast<decltype(closure)&&>(closure), static_cast<decltype(argument)&&>(argument))) {};
using TakesKey = decltype([](lc::OnceKey& key) noexcept { return key.uses; });
static_assert(std::is_invocable_v<decltype(once_with_probe), TakesKey&&, lc::OnceKey&>);
static_assert(!std::is_invocable_v<decltype(once_with_probe), TakesKey&&, lc::OnceContext&>);
static_assert(!std::is_invocable_v<decltype(once_with_probe), TakesKey&, lc::OnceKey&>);
// The result of the once door is the result of the call of its closure, a
// reference included, also for a closure that holds a linear value.  A named
// closure, and arguments that the closure does not take, name no result.
template <class Closure, class... Arguments>
concept NamesOnceResult = requires { typename once_result_t<Closure, Arguments...>; };
using HoldsTokenOnce = decltype([held = lc::Token{}]() mutable noexcept { drop(static_cast<lc::Token&&>(held)); });
using GivesOnceReference = decltype([](lc::OnceKey& key) noexcept -> lc::OnceKey& { return key; });
static_assert(std::is_same_v<once_result_t<GiveOne>, int> && std::is_same_v<once_result_t<HoldsTokenOnce>, void>
              && std::is_same_v<once_result_t<TakesKey, lc::OnceKey&>, decltype(lc::OnceKey{}.uses)>
              && std::is_same_v<once_result_t<GivesOnceReference, lc::OnceKey&>, lc::OnceKey&>);
static_assert(NamesOnceResult<GiveOne> && !NamesOnceResult<GiveOne&> && !NamesOnceResult<TakesKey, lc::OnceContext&>);

// The gate of the bodies of the element doors and the frame doors.  A
// closure that holds a token by value holds a linear value, also through a
// struct that holds one.  A capture by const reference and a parameter hold
// none.
using HoldsTokenBody = decltype([held = lc::Token{}](int& count) noexcept {
    static_cast<void>(held);
    ++count;
});
using HoldsHolderBody = decltype([held = lc::HoldsToken{}](int& count) noexcept { count += held.count; });
using TakesTokenBody = decltype([](lc::Token& token) noexcept { static_cast<void>(token); });
static_assert(!HoldsNoLinearValue<HoldsTokenBody>);
static_assert(!HoldsNoLinearValue<HoldsHolderBody&&>);
static_assert(HoldsNoLinearValue<TakesTokenBody>);
static_assert([] consteval {
    lc::Token token{};
    lc::Token const& reader = token;
    auto const borrows = [&reader](int& count) noexcept {
        static_cast<void>(reader);
        ++count;
    };
    bool const holds_none = HoldsNoLinearValue<decltype(borrows)>;
    drop(static_cast<lc::Token&&>(token));
    return holds_none;
}());

// The lent call tests.  A body that holds a token by value is no lent body,
// and a pointer to a member is no body.  The result type is the type of the
// call.  A void result takes each result, a result converts as a prvalue, and
// a conversion that binds a reference to a temporary is refused.  Each test of
// a result agrees with the trait of the standard library that it replaces.
namespace linear_checks {
struct Member {
    int value = 0;
    [[nodiscard]] constexpr int read() const noexcept { return value; }
};
struct NoMove {
    constexpr NoMove() noexcept = default;
    NoMove(NoMove&&) = delete("a check of a result that cannot move");
};
struct ExplicitFromInt {
    constexpr explicit ExplicitFromInt(int /*value*/) noexcept {}
};
// The check needs an implicit conversion that can throw.
struct ThrowingFromInt {
    ThrowingFromInt(int /*value*/) {}
};
struct GivesInt {
    int operator()() const noexcept;
};
struct GivesIntMaybeThrows {
    int operator()() const;
};
struct GivesIntReference {
    int& operator()() const noexcept;
};
struct GivesNoMove {
    NoMove operator()() const noexcept;
};
}  // namespace linear_checks

static_assert(LentCall<TakesTokenBody&, lc::Token&> && !LentCall<TakesTokenBody&, int&>);
static_assert(!LentCall<HoldsTokenBody&, int&> && !LentNothrowCall<HoldsTokenBody&, int&>);
static_assert(std::is_invocable_v<decltype(&lc::Member::read), lc::Member const&>
              && !LentCall<decltype(&lc::Member::read), lc::Member const&>);
static_assert(LentNothrowCall<lc::GivesInt const&> && LentCall<lc::GivesIntMaybeThrows const&>
              && !LentNothrowCall<lc::GivesIntMaybeThrows const&>);
static_assert(std::is_same_v<lent_result_t<lc::GivesInt const&>, int>
              && std::is_same_v<lent_result_t<lc::GivesIntReference const&>, int&>
              && std::is_same_v<lent_result_t<TakesTokenBody&, lc::Token&>, void>);

template <class Result, class Callee>
inline constexpr bool agrees_on_result =
    LentCallTo<Result, Callee> == std::is_invocable_r_v<Result, Callee>
    && LentNothrowCallTo<Result, Callee> == std::is_nothrow_invocable_r_v<Result, Callee>;

static_assert(agrees_on_result<void, lc::GivesInt const&> && LentCallTo<void, lc::GivesInt const&>);
static_assert(agrees_on_result<long, lc::GivesInt const&> && LentNothrowCallTo<long, lc::GivesInt const&>);
static_assert(agrees_on_result<lc::ExplicitFromInt, lc::GivesInt const&>
              && !LentCallTo<lc::ExplicitFromInt, lc::GivesInt const&>);
static_assert(agrees_on_result<lc::ThrowingFromInt, lc::GivesInt const&>
              && LentCallTo<lc::ThrowingFromInt, lc::GivesInt const&>
              && !LentNothrowCallTo<lc::ThrowingFromInt, lc::GivesInt const&>);
static_assert(agrees_on_result<long, lc::GivesIntMaybeThrows const&> && LentCallTo<long, lc::GivesIntMaybeThrows const&>
              && !LentNothrowCallTo<long, lc::GivesIntMaybeThrows const&>);
static_assert(agrees_on_result<long const&, lc::GivesInt const&> && !LentCallTo<long const&, lc::GivesInt const&>);
static_assert(agrees_on_result<int const&, lc::GivesIntReference const&>
              && LentNothrowCallTo<int const&, lc::GivesIntReference const&>);
static_assert(agrees_on_result<lc::NoMove, lc::GivesNoMove const&>
              && LentNothrowCallTo<lc::NoMove, lc::GivesNoMove const&>);
static_assert(!LentCallTo<void, HoldsTokenBody&, int&> && !LentNothrowCallTo<void, HoldsTokenBody&, int&>);

// The door end_unrun_body ends a body that holds a token by value, and it
// refuses a body that holds a sum of a token, because the end of the body
// would end the sum with no consume.
using HoldsSumBody = decltype([held = lc::TokenSum{}]() noexcept { static_cast<void>(held); });
inline constexpr auto unrun_probe =
    [](auto&& body) -> decltype(end_unrun_body(static_cast<decltype(body)&&>(body), UnrunReason::refusal_test)) {};
static_assert(UnrunBody<HoldsTokenBody> && !UnrunBody<HoldsSumBody>);
static_assert(std::is_invocable_v<decltype(unrun_probe), HoldsTokenBody&&>);
static_assert(!std::is_invocable_v<decltype(unrun_probe), HoldsSumBody&&>);

// A body with a reference to a linear value that it can consume holds the
// value too: a reference member that is not const, or a reference to const of
// a class that consumes a const object.  A reference to const of each other
// class only reads.
namespace linear_checks {
struct[[= linear{}]] ConstSink {
    int handle = 0;
    constexpr ConstSink() noexcept = default;
    constexpr ConstSink(ConstSink&&) noexcept = default;
    constexpr ConstSink& operator=(ConstSink&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    ConstSink(ConstSink const&) = delete("a linear value of the check does not copy");
    void end() const&& noexcept {}
};
struct ReadsToken {
    Token const& token;
};
struct ReadsConstSink {
    ConstSink const& sink;
};
struct ReadsCount {
    int& count;
};
}  // namespace linear_checks

static_assert(borrows_linear_to_consume(^^lc::HoldsReference) && !HoldsNoLinearValue<lc::HoldsReference>);
static_assert(!borrows_linear_to_consume(^^lc::ReadsToken) && HoldsNoLinearValue<lc::ReadsToken>);
static_assert(consumes_through_const(^^lc::ConstSink) && !consumes_through_const(^^lc::Token));
static_assert(borrows_linear_to_consume(^^lc::ReadsConstSink) && !HoldsNoLinearValue<lc::ReadsConstSink>);
static_assert(!borrows_linear_to_consume(^^lc::ReadsCount) && HoldsNoLinearValue<lc::ReadsCount>);

// The lent door refuses a call whose reference result can name the storage of
// an rvalue argument: a member of a temporary of a class, and a temporary
// scalar that the body takes by a reference.  An lvalue argument, an index
// that the body takes by value (the leaves of foundation/core/Reduce.h), and
// a scalar by value with a result of its type pass.
namespace linear_checks {
struct KeyedRecord {
    int key = 0;
    int tag = 0;
};
struct RecordKey {
    int const& operator()(KeyedRecord const& held) const noexcept;
};
struct LargerOf {
    int const& operator()(int const& left, int const& right) const noexcept;
};
struct LeafAt {
    unsigned long const& operator()(unsigned long position) const noexcept;
};
struct ElementAt {
    int const& operator()(int position) const noexcept;
};
}  // namespace linear_checks

inline constexpr auto lent_probe = [](auto&& body, auto&&... arguments)
    -> decltype(call_lent(static_cast<decltype(body)&&>(body), static_cast<decltype(arguments)&&>(arguments)...)) {};
static_assert(!std::is_invocable_v<decltype(lent_probe), lc::RecordKey, lc::KeyedRecord&&>);
static_assert(std::is_invocable_v<decltype(lent_probe), lc::RecordKey, lc::KeyedRecord&>);
static_assert(!std::is_invocable_v<decltype(lent_probe), lc::LargerOf, int&&, int&&>);
static_assert(!std::is_invocable_v<decltype(lent_probe), lc::LargerOf, int&, int&&>);
static_assert(std::is_invocable_v<decltype(lent_probe), lc::LargerOf, int&, int&>);
static_assert(std::is_invocable_v<decltype(lent_probe), lc::LeafAt&, unsigned long&&>);
static_assert(std::is_invocable_v<decltype(lent_probe), lc::ElementAt, int&&>);
// The lent door refuses a body that holds a token by value, also a body that
// no call with the arguments fits.
static_assert(!std::is_invocable_v<decltype(lent_probe), HoldsTokenBody&, int&>);
static_assert(!std::is_invocable_v<decltype(lent_probe), HoldsTokenBody&, lc::Token&>);
static_assert(std::is_invocable_v<decltype(lent_probe), TakesTokenBody&, lc::Token&>);

// The lent door of a made argument builds a parameter with no copy and no move in
// place, which call_lent cannot do.  It refuses a body that holds a token by value and a
// body whose result is a reference.
namespace linear_checks {
struct Seated {
    int place = 0;
    constexpr explicit Seated(int value) noexcept : place{value} {}
    Seated(Seated const&) = delete("a seated value of the check has no copy and no move");
};
struct MakesSeated {
    constexpr Seated operator()() const noexcept { return Seated{4}; }
};
struct AddsSeated {
    constexpr int operator()(int left, Seated right) const noexcept { return left + right.place; }
};
struct GivesReference {
    int const& operator()(int const& left, Seated right) const noexcept;
};
}  // namespace linear_checks
inline constexpr auto made_probe =
    [](auto&& body) -> decltype(call_lent_with_made(static_cast<decltype(body)&&>(body), 3, lc::MakesSeated{})) {
    return call_lent_with_made(static_cast<decltype(body)&&>(body), 3, lc::MakesSeated{});
};
static_assert(made_probe(lc::AddsSeated{}) == 7);
static_assert(!std::is_invocable_v<decltype(lent_probe), lc::AddsSeated, int&&, lc::Seated&&>);
static_assert(!std::is_invocable_v<decltype(made_probe), lc::GivesReference>);
static_assert(!std::is_invocable_v<decltype(made_probe), HoldsTokenBody&>);
static_assert(takes_reference_at(^^lc::LargerOf, 1) && !takes_reference_at(^^lc::LeafAt, 0));
static_assert(holds_in_storage(^^lc::KeyedRecord, ^^int) && !holds_in_storage(^^lc::ReadsCount, ^^int));

}  // namespace foundation::linear
