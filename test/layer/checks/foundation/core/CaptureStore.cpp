// The compile-time checks of foundation/core/CaptureStore.h.

#include <foundation/core/CaptureStore.h>

#include <foundation/Brand.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Array.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Link.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/StaticText.h>

#include <concepts>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::capture_store_checks {

// Objects that a body can capture.  A Holder holds a View in a member, a Cache
// stores a View through a method, and a Cell holds a mutable View.
struct Holder {
    View<int> view{};
};
class Cache {
public:
    void remember(View<int> run) noexcept { last_ = run; }
    [[nodiscard]] std::size_t size() const noexcept { return last_.size(); }

private:
    View<int> last_{};
};
struct Cell {
    mutable View<int> cache{};
};
template <class Tag>
struct Tagged {
    int value = 0;
};
struct UndeclaredTag;

// A brand of one instance that names no scope, as the brand of an erased Ref
// or of a Ref that a body keeps.
struct CheckBrand {};

// True when the walk refuses a body of the class Body that the door takes
// with no name.
template <class Body>
[[nodiscard]] consteval bool is_refused() {
    return stores_borrow_outside_(^^Body, BodyForm::unnamed);
}

// A capture by reference of a borrow slot refuses the body: a View of const
// elements, an Option of a Ref of a brand that names no scope, a list of
// Views, and an object that holds or stores a View.
consteval bool are_slot_captures_refused() {
    View<int const> stored{};
    Option<Ref<int, CheckBrand>> escaped{none};
    FixedList<View<int const>, 2> views{};
    Holder holder{};
    Cache cache{};
    auto into_view = [&stored](auto run) noexcept { stored = run; };
    auto into_ref = [&escaped](auto run) noexcept { static_cast<void>(run); };
    auto into_list = [&views](auto run) noexcept { static_cast<void>(run); };
    auto into_holder = [&holder](auto run) noexcept { static_cast<void>(run); };
    auto into_cache = [&cache](auto run) noexcept { static_cast<void>(run); };
    return is_refused<decltype(into_view)>() && is_refused<decltype(into_ref)>() && is_refused<decltype(into_list)>()
        && is_refused<decltype(into_holder)>() && is_refused<decltype(into_cache)>();
}
static_assert(are_slot_captures_refused());

// The same slots behind an indirection: the field of [this] of an object that
// holds a View, a Ref of it by value, an owner of Views by reference, a
// mutable member of a const object, and the elements of a ViewMut of an outer
// frame that are Views.  A class that is incomplete in the unit stops the
// build with its name, so the fixture
// neg_core_store_capture_reaches_an_incomplete_class pins that refusal.
struct HolderWithBody {
    View<int> view{};
    [[nodiscard]] consteval auto body() {
        return [this](auto run) noexcept { static_cast<void>(run); };
    }
};
using ThisOfHolder = decltype(std::declval<HolderWithBody&>().body());
struct RefOfHolder {
    Ref<Holder, CheckBrand> holder;
};
struct OwnerOfViews {
    HeapArray<View<int>>& views;
};
struct ConstCell {
    Cell const& cell;
};
// A frame door gives its body the scope brand of the frame, so the shapes of
// an outer frame take the brand as a template argument, and the brand stays in
// the body of the check that makes it.
template <class Brand>
struct OuterRunOfViews {
    ViewMut<View<int>, Brand>& outer;
};
consteval bool is_outer_run_of_views_refused() {
    using FrameScope = CRUCIBLE_SCOPE_BRAND;
    return is_refused<OuterRunOfViews<FrameScope>>();
}
static_assert(is_refused<ThisOfHolder>() && is_refused<RefOfHolder>() && is_refused<OwnerOfViews>());
static_assert(is_refused<ConstCell>() && is_outer_run_of_views_refused());

// C++ const does not go through a reference member, the target of a pointer
// or a mutable member of a part, so a capture by const reference still
// reaches the slots there: a reference member to a holder of a View, the
// pointer of [this] of a closure to a holder of a View, and a mutable View in
// a member by value.
struct HolderByReference {
    Holder& holder;
};
struct CellInside {
    Cell cell;
};
struct ConstHolderByReference {
    HolderByReference const& part;
};
struct ConstThisOfHolder {
    ThisOfHolder const& body;
};
struct ConstCellInside {
    CellInside const& part;
};
static_assert(is_refused<ConstHolderByReference>() && is_refused<ConstThisOfHolder>());
static_assert(is_refused<ConstCellInside>());

// A const Link of the base gives its target only as const (the check file of
// foundation/core/Link.h pins each door), so the walk reads the target as
// const: a capture by const reference of a node with a View behind a Link
// passes.  A const Ref gives its target as it is, so the same node behind a
// Ref refuses the body.
struct LinkedHolder {
    using brand_type = CheckBrand;
    View<int> view{};
    Link<LinkedHolder, CheckBrand> next{};
};
struct ConstLinkOfHolder {
    Link<LinkedHolder, CheckBrand> const& link;
};
struct ConstRefOfHolder {
    Ref<LinkedHolder, CheckBrand> const& ref;
};
static_assert(!is_refused<ConstLinkOfHolder>() && is_refused<ConstRefOfHolder>());

// A capture that writes no borrow slot passes: an int by reference, a View by
// const reference or by value, an inline owner of ints, an owner of ints on
// the heap, an arena, a ViewMut and a Ref of an outer frame, a class of an
// undeclared tag, and a function pointer.
consteval bool are_plain_captures_admitted() {
    int count = 0;
    View<int const> const seen{};
    View<int> run_copy{};
    FixedArray<int, 4> array{};
    auto counts = [&count](auto run) noexcept { count += static_cast<int>(run.size()); };
    auto reads = [&seen](auto run) noexcept { static_cast<void>(run); };
    auto copies = [run_copy](auto run) noexcept { static_cast<void>(run); };
    auto writes_ints = [&array](auto run) noexcept { static_cast<void>(run); };
    return !is_refused<decltype(counts)>() && !is_refused<decltype(reads)>() && !is_refused<decltype(copies)>()
        && !is_refused<decltype(writes_ints)>();
}
static_assert(are_plain_captures_admitted());

struct OwnerOfInts {
    HeapArray<int>& values;
};
// The family tag of the arena that a capture below names.
struct[[= ::foundation::brand::arena_family_brand{}]] CheckArena final {};
struct ArenaOfEpoch {
    BumpArena<CheckArena>& arena;
};
template <class Brand>
struct OuterRun {
    ViewMut<int, Brand>& outer;
};
template <class Brand>
struct OuterRef {
    Ref<int, Brand>& outer;
};
consteval bool are_outer_borrows_admitted() {
    using FrameScope = CRUCIBLE_SCOPE_BRAND;
    return !is_refused<OuterRun<FrameScope>>() && !is_refused<OuterRef<FrameScope>>();
}
struct TaggedValue {
    Tagged<UndeclaredTag>& tagged;
};
struct Callback {
    void (*&callback)();
};
static_assert(!is_refused<OwnerOfInts>() && !is_refused<ArenaOfEpoch>() && are_outer_borrows_admitted());
static_assert(!is_refused<TaggedValue>() && !is_refused<Callback>());

// An array gives its element in the region of the array, also behind a
// reference or a pointer, and the element is a complete class or the check
// stops the build.  So a capture of an array of plain objects passes, and an
// array of objects with a View is a borrow slot where the body writes it.  The
// fixture neg_core_store_capture_reaches_an_array_of_an_incomplete_class pins
// the refusal of an incomplete element.
static_assert(!stores_borrow_in_(^^Tagged<UndeclaredTag> (&)[3]) && !stores_borrow_in_(^^Tagged<UndeclaredTag>[3]));
static_assert(stores_borrow_in_(^^Holder (&)[3]) && !stores_borrow_in_(^^Holder const (&)[3]));
static_assert(!stores_borrow_in_(^^Holder[3]) && stores_borrow_in_(^^Holder (*)[3]));
static_assert(!stores_borrow_in_(^^Tagged<int> const (*)[3]));

// A named class of a body is a borrow slot of its own: the caller reads its
// members after the call.  The same class with no name passes.  A const named
// class writes only its mutable members.  A specialization has no identifier, and
// it is a named class too.
struct NamedBody {
    View<int> stored{};
};
template <class T>
struct NamedTemplateBody {
    View<T> stored{};
};
static_assert(stores_borrow_outside_(^^NamedBody, BodyForm::named));
static_assert(!stores_borrow_outside_(^^NamedBody, BodyForm::unnamed));
static_assert(!stores_borrow_outside_(^^NamedBody const, BodyForm::named));
static_assert(!StoresNoBorrowOutside<NamedBody&> && StoresNoBorrowOutside<NamedBody&&>);
static_assert(!StoresNoBorrowOutside<Cell const&> && StoresNoBorrowOutside<Cell const>);
static_assert(!StoresNoBorrowOutside<NamedTemplateBody<int>&> && StoresNoBorrowOutside<NamedTemplateBody<int>>);
static_assert(StoresNoBorrowOutside<NamedTemplateBody<int> const&>);

// An element that a door lends for writing (LentElement).  A loan of an outer call
// and a loan of static storage pass, because a body makes no value of either brand.
// A loan of a named tag and a loan with a stated brand are refused, because a body
// can open its own arena of the tag and can build its own object of the class.
consteval bool is_loan_of_a_call_lent() {
    auto const [is_lent, list] =
        with_mut(FixedList<int, 1>{}, [](auto run) noexcept { return LentElement<Option<decltype(run)>>; });
    return is_lent;
}
static_assert(is_loan_of_a_call_lent());
static_assert(LentElement<Option<Ref<int const, StaticStorageBrand>>>);
static_assert(!LentElement<Option<Ref<int, CheckArena>>>);
static_assert(!LentElement<Option<Ref<int, CheckBrand>>>);
static_assert(LentElement<int> && LentElement<Tagged<UndeclaredTag>> && !LentElement<Cache> && !LentElement<int*>);
// A const element keeps a borrow only in a mutable member.
static_assert(LentElement<Cache const> && !LentElement<Cell const>);
// A static object that a loan names can hold a slot of its own.
static_assert(!LentElement<Ref<Cache, StaticStorageBrand>> && LentElement<Ref<Cache const, StaticStorageBrand>>);
// An argument that a door forwards (LentArgument).  A value of the body keeps what it
// keeps, but a reference to a slot and a value that names one do not pass.
static_assert(LentArgument<int&> && LentArgument<View<int>> && LentArgument<View<int> const&> && LentArgument<Cache>);
static_assert(!LentArgument<View<int>&> && !LentArgument<Cache&> && !LentArgument<Cell const&>);
static_assert(!LentArgument<Cache*> && !LentArgument<Ref<Cache, CheckBrand>>);
static_assert(LentArgument<Ref<Cache const, CheckBrand>>);
// A borrow that is a const member takes no other value, so its holder passes.
struct BoundOnce {
    Ref<int, CheckBrand> const target;
};
static_assert(LentArgument<BoundOnce&> && LentArgument<BoundOnce>);
// The call makes the body the owner of an rvalue that can keep a borrow, and of no other
// argument.  Such an rvalue moves with no throw.
static_assert(GivenAsValue<View<int>> && GivenAsValue<Cache> && GivenAsValue<int const*> && GivenAsValue<Cell const>);
static_assert(!GivenAsValue<int> && !GivenAsValue<View<int>&> && !GivenAsValue<View<int> const>);
static_assert(!GivenAsValue<BoundOnce>);
struct ThrowingMove {
    View<int const> note{};
    ThrowingMove() noexcept = default;
    ThrowingMove(ThrowingMove&& other) noexcept(false) : note{other.note} {}
};
struct NoMove {
    int number = 0;
    NoMove() noexcept = default;
    NoMove(NoMove&&) = delete("the check moves no object");
};
static_assert(!LentArgument<ThrowingMove> && !LentArgument<int const* [2]> && LentArgument<NoMove>);
// The windows of foundation/AlignedBytes.h take only a BitValid element, and no
// address is one, so their doors do not ask the element.
static_assert(BitValid<int> && !BitValid<int const*> && !BitValid<View<int>> && !BitValid<Cache>);
static_assert(!BitValid<Ref<int const, StaticStorageBrand>>);
// StoresNoBorrowOfPart reads the root in the same region.  The View of each of
// these classes can name the int that the door lends.
static_assert(!StoresNoBorrowOfPart<Cell const&, int> && !StoresNoBorrowOfPart<NamedTemplateBody<int>&, int>);
static_assert(StoresNoBorrowOfPart<NamedBody const&, int> && StoresNoBorrowOfPart<NamedTemplateBody<int>, int>);

// A named lambda that can write its captures is such a slot: its next call reads
// what this call left there.  A lambda whose call is const writes none
// (writes_captures_ below).  A const object and a lambda with no name take no such
// question.
template <class Closure>
consteval bool is_kept_lambda_read_only(Closure const& /*lambda*/) {
    return StoresNoBorrowOutside<Closure&>;
}
consteval bool does_the_gate_ask_for_the_call() {
    // A capture by copy of a const object is const, and no body writes it.  So
    // each lambda starts its capture from the object.
    View<int> const start{};
    auto const plain = [kept = start](int) { return kept.size(); };
    auto const generic = [kept = start](auto const& run) { return kept.size() + run.size(); };
    auto const with_a_head = [kept = start]<class Outer>(Outer& outer) { return kept.size() + outer.size(); };
    auto const writes = [kept = start](auto run) mutable { kept = run; };
    auto const writes_itself = [kept = start](this auto& self, auto run) { self.keep(kept, run); };
    auto const unasked = [kept = start]<class T>(View<T> run) { return kept.size() + run.size(); };
    return is_kept_lambda_read_only(plain) && is_kept_lambda_read_only(generic) && is_kept_lambda_read_only(with_a_head)
        && !is_kept_lambda_read_only(writes) && !is_kept_lambda_read_only(writes_itself)
        && !is_kept_lambda_read_only(unasked)
        && StoresNoBorrowOutside<decltype(unasked)&> && StoresNoBorrowOutside<std::remove_const_t<decltype(unasked)>>;
}
static_assert(does_the_gate_ask_for_the_call());

// A lambda whose call is const writes no capture, also a generic one.  The question
// makes no instance of a generic body: each one here stops the build for the argument
// of the question.
template <class Closure>
consteval bool can_write_its_captures(Closure const& /*lambda*/) {
    return writes_captures_(^^Closure);
}
template <class Argument>
inline constexpr bool is_real_argument = !std::is_same_v<std::remove_cvref_t<Argument>, TwinArgument>;

consteval bool does_no_const_lambda_write() {
    int const number = 1;
    auto const plain = [number](int) { return number; };
    auto const generic = [number](auto one) {
        static_assert(is_real_argument<decltype(one)>);
        return number + one;
    };
    auto const by_reference = [number](auto const& one, auto&& other) noexcept -> int {
        static_assert(is_real_argument<decltype(one)>);
        return number + one + other;
    };
    auto const of_four = [number](auto one, auto, auto const&, auto const&) {
        static_assert(is_real_argument<decltype(one)>);
        return number + one;
    };
    auto const of_eight = [number](auto one, auto, auto, auto, auto, auto const&, auto const&, auto&&) {
        static_assert(is_real_argument<decltype(one)>);
        return number + one;
    };
    return !can_write_its_captures(plain) && !can_write_its_captures(generic) && !can_write_its_captures(by_reference)
        && !can_write_its_captures(of_four) && !can_write_its_captures(of_eight);
}
static_assert(does_no_const_lambda_write());

// A mutable lambda and one that takes its own object can write a capture.
consteval bool can_each_other_lambda_write() {
    auto const plain = [calls = 0](int) mutable { return ++calls; };
    auto const generic = [calls = 0](auto one) mutable {
        static_assert(is_real_argument<decltype(one)>);
        return calls += one;
    };
    auto const by_object = [calls = 0](this auto& self, auto one) {
        static_assert(is_real_argument<decltype(one)>);
        return self.add(calls, one);
    };
    auto const of_eight = [calls = 0](auto one, auto, auto, auto, auto, auto, auto, auto) mutable {
        static_assert(is_real_argument<decltype(one)>);
        return calls += one;
    };
    auto const by_object_of_eight = [calls = 0](this auto& self, auto one, auto, auto, auto, auto, auto, auto, auto) {
        static_assert(is_real_argument<decltype(one)>);
        return self.add(calls, one);
    };
    return can_write_its_captures(plain) && can_write_its_captures(generic) && can_write_its_captures(by_object)
        && can_write_its_captures(of_eight) && can_write_its_captures(by_object_of_eight);
}
static_assert(can_each_other_lambda_write());

// Four const lambdas that the question cannot call, so each counts as one that writes.
consteval bool does_each_unasked_lambda_write() {
    int const number = 1;
    auto const constrained = [number](std::integral auto one) { return number + one; };
    auto const typed = [number](auto one, View<int> const& run) {
        static_assert(is_real_argument<decltype(one)>);
        return number + one + run.size();
    };
    auto const with_a_pack = [number](auto one, auto const&... others) {
        static_assert(is_real_argument<decltype(one)>);
        return number + one + sizeof...(others);
    };
    auto const of_nine = [number](auto one, auto, auto, auto, auto, auto, auto, auto, auto) {
        static_assert(is_real_argument<decltype(one)>);
        return number + one;
    };
    return can_write_its_captures(constrained) && can_write_its_captures(typed) && can_write_its_captures(with_a_pack)
        && can_write_its_captures(of_nine);
}
static_assert(does_each_unasked_lambda_write());

// The stash shapes of the frame doors: a body that keeps a Ref of an element
// or of the object of a Box, a Ref of the link of a chain, a View of the
// elements of a list or a TextView of a text, in a variable that it captures
// by reference.  The negative fixtures neg_core_*_kept_past_its_frame give
// one door of each shape.
struct InnerBrand {};
struct Inner {
    using brand_type = InnerBrand;
    int child = 0;
};
struct LinkBrand {};
struct Link {
    using brand_type = LinkBrand;
    Box<int> box;
};
consteval bool are_stash_shapes_refused() {
    Option<Ref<Inner, InnerBrand>> inner{none};
    Option<Ref<Link, LinkBrand>> link{none};
    View<unsigned long const> elements{};
    TextView characters{};
    auto keeps_an_element = [&inner](Inner& first) noexcept { static_cast<void>(first); };
    auto keeps_a_link = [&link](auto run) noexcept { static_cast<void>(run); };
    auto keeps_elements = [&elements](View<unsigned long const> run) noexcept { elements = run; };
    auto keeps_characters = [&characters](TextView run) noexcept { characters = run; };
    return is_refused<decltype(keeps_an_element)>() && is_refused<decltype(keeps_a_link)>()
        && is_refused<decltype(keeps_elements)>() && is_refused<decltype(keeps_characters)>();
}
static_assert(are_stash_shapes_refused());

// An owner of the base that states owns_its_storage gives its type arguments
// and no member: a capture of it by reference passes, also with a member that
// would be a borrow slot.  A class outside the base with the same mark is
// read member by member below.
struct[[= owns_its_storage{}]] MarkedOwnerOfTheBase {
    Option<View<int>> held{};
};
struct CapturesMarkedOwnerOfTheBase {
    MarkedOwnerOfTheBase& owner;
};
static_assert(!is_refused<CapturesMarkedOwnerOfTheBase>());

// A handle of the base that states keeps_own_borrows, such as an epoch, is no
// borrow slot: a capture of it by reference passes, also with a member that
// would be a borrow slot.  A class outside the base with the same mark is read
// member by member below.
struct EpochOwner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ByteCount epoch_budget() noexcept { return ByteCount{4096}; }
    };
    ::foundation::alloc::EpochArena<Scratch> arena;
};
struct CapturesEpoch {
    using brand_type = ::foundation::alloc::EpochOf<EpochOwner::Scratch>;
    ::foundation::alloc::Epoch<brand_type>& epoch;
};
struct[[= keeps_own_borrows{}]] MarkedHandleOfTheBase {
    Option<View<int>> held{};
};
struct CapturesMarkedHandleOfTheBase {
    MarkedHandleOfTheBase& handle;
};
struct UnmarkedHandleOfTheBase {
    Option<View<int>> held{};
};
struct CapturesUnmarkedHandleOfTheBase {
    UnmarkedHandleOfTheBase& handle;
};
static_assert(!is_refused<CapturesEpoch>() && !is_refused<CapturesMarkedHandleOfTheBase>());
static_assert(is_refused<CapturesUnmarkedHandleOfTheBase>());

// A CallRef hides the captures of its callable (calls_erased{}), so the walk reads it as
// a borrow slot, whatever its signature: in a capture by const reference, in a member of
// a captured object, and as the body itself, which the caller names or gives as an
// rvalue.
template <class Signature>
struct CapturesCallRef {
    CallRef<Signature> const& call;
};
struct HoldsACallRef {
    CallRef<void() noexcept> call;
};
struct CapturesHolderOfACallRef {
    HoldsACallRef const& holder;
};
static_assert(is_refused<CapturesCallRef<void(View<int const>) noexcept>>());
static_assert(is_refused<CapturesCallRef<void(int) noexcept>>());
static_assert(is_refused<CapturesCallRef<bool() noexcept>>());
static_assert(is_refused<CapturesHolderOfACallRef>());
// An ErasedCall hides the type of its frame in the same way.
struct CapturesErasedCall {
    ErasedCall const& call;
};
static_assert(is_refused<CapturesErasedCall>() && !LentArgument<ErasedCall const&>);
static_assert(!StoresNoBorrowOutside<CallRef<bool() noexcept>>);
static_assert(!StoresNoBorrowOutside<CallRef<bool() noexcept>&>);
static_assert(!StoresNoBorrowOutside<CallRef<bool() noexcept> const&>);
static_assert(!LentElement<CallRef<bool() noexcept> const> && !LentArgument<CallRef<bool() noexcept> const&>);

// The pointer of a StaticText names static storage (refers_static{} of
// foundation/Transfer.h), so a capture by reference of an Option of a
// StaticText passes.  The mark covers only the pointer members of the
// marked class: a marked class with a View in a member still refuses.  Its
// one constructor is consteval, as the check of the mark asks.
class[[= ::foundation::transfer::refers_static{}]] StaticAndView {
public:
    consteval StaticAndView() noexcept {}

private:
    StaticText text_{"text"};
    View<int> view_{};
};
struct CapturesStaticText {
    Option<StaticText>& text;
};
struct CapturesStaticAndView {
    StaticAndView& mixed;
};
static_assert(type_parts_v<StaticText>.refers_static && type_parts_v<StaticAndView>.refers_static);
static_assert(!is_refused<CapturesStaticText>() && is_refused<CapturesStaticAndView>());

// C++ writes no const member, and a class with one has no assignment, so a
// capture by reference of an object with a const View passes, also of an
// object that holds such an object by value.  An owner and a class with raw
// storage build a value again in place, so a const View of a value of an
// Option or of a FixedList still refuses the body.
struct ConstView {
    View<int> const view{};
};
struct HoldsConstView {
    ConstView part{};
};
struct CapturesConstView {
    ConstView& held;
};
struct CapturesHeldConstView {
    HoldsConstView& held;
};
struct CapturesOptionOfConstView {
    Option<ConstView>& held;
};
struct CapturesListOfConstView {
    FixedList<ConstView, 2>& held;
};
static_assert(!is_refused<CapturesConstView>() && !is_refused<CapturesHeldConstView>());
static_assert(is_refused<CapturesOptionOfConstView>() && is_refused<CapturesListOfConstView>());

}  // namespace detail::capture_store_checks

}  // namespace foundation::core

// A class outside the base that states an owner mark (owns_its_storage,
// by_arguments, payload_cell or synchronized) or derives from OwnerCore: the
// walk trusts no such mark outside foundation and fixy, so it reads the
// members, and an Option of a View in one is a borrow slot.
namespace capture_store_outside_checks {

namespace core = ::foundation::core;
namespace transfer = ::foundation::transfer;

struct[[= core::owns_its_storage{}]] OwnerStash {
    core::Option<core::View<int>> held{};
};
struct[[= transfer::by_arguments{}]] ArgumentsStash {
    core::Option<core::View<int>> held{};
};
struct[[= transfer::payload_cell{}]] CellStash {
    core::Option<core::View<int>> held{};
};
struct[[= transfer::synchronized{}]] SynchronizedStash {
    core::Option<core::View<int>> held{};
};
template <class Stash>
struct CapturesStash {
    Stash& stash;
};
template <class Stash>
consteval bool is_stash_refused() {
    return core::detail::stores_borrow_outside_(^^CapturesStash<Stash>, core::detail::BodyForm::unnamed);
}
static_assert(is_stash_refused<OwnerStash>() && is_stash_refused<ArgumentsStash>());
static_assert(is_stash_refused<CellStash>() && is_stash_refused<SynchronizedStash>());
struct[[= core::keeps_own_borrows{}]] HandleStash {
    core::Option<core::View<int>> held{};
};
static_assert(is_stash_refused<HandleStash>());
// The walk trusts filled_by_frame{} only on a class of the base, so a class
// outside the base that states it gets no bit, and its View is a borrow slot.
struct[[= core::filled_by_frame{}]] FrameSlotStash {
    core::Option<core::View<int>> held{};
};
static_assert(!core::detail::type_parts_v<FrameSlotStash>.is_frame_slot && is_stash_refused<FrameSlotStash>());

// The walk trusts refers_static{} only on a class of the base, so a class
// outside the base that states it gets no bit, and the walk reads each of its
// pointer members as a borrow slot.
struct[[= transfer::refers_static{}]] StaticStash {
    int count = 0;
};
static_assert(!core::detail::type_parts_v<StaticStash>.refers_static);

// The walk trusts refers_deep{} only on a class of the base, so a borrow
// outside the base that states it and gives its target as it is refuses a
// capture by const reference that reaches a View through it.
template <class Target>
struct[[= transfer::refers_deep{}]] OutsideDeep {
    core::View<Target> targets{};
};
static_assert(is_stash_refused<OutsideDeep<core::Option<core::View<int>>> const>());

// The walk reads the target of a borrow that its statement names
// (borrow_target of foundation/core/TypeParts.h).  A borrow by value whose
// first type argument is const and whose named target holds a writable View
// reaches that View, and a borrow whose named target is const does not.
struct ViewHolder {
    core::Option<core::View<int>> kept{};
};
template <class First, class Target>
struct[[= transfer::refers{^^Target}]] NamedTarget {
    core::View<Target> targets{};
};
template <class Borrow>
struct CapturesBorrow {
    Borrow borrow;
};
template <class Borrow>
consteval bool is_borrow_refused() {
    return core::detail::stores_borrow_outside_(^^CapturesBorrow<Borrow>, core::detail::BodyForm::unnamed);
}
static_assert(is_borrow_refused<NamedTarget<ViewHolder const, ViewHolder>>());
static_assert(!is_borrow_refused<NamedTarget<ViewHolder, ViewHolder const>>());

// A class outside the base proves nothing with a scope brand that it names, so
// the walk reads its members: a Keeper names the brand itself, and a Noted names
// it in its loan.  A class of the base that names the brand only through another
// argument hides none of them: an Option of a Keeper gives the Keeper, an Option
// of a ViewMut gives the elements of the run, and an Atomic of a pointer and a
// View of branded values are slots themselves.  A Ref with a brand that only
// names the scope is a slot too, because to() gives such a Ref for a local of the
// body.  The same objects by value or behind a const reference take no borrow,
// and a class with a loan and a number has no slot.
//
// The walk trusts a class of the base that takes the brand of the call as an
// argument, and it reads none of its members.  Each such class names what it
// holds in its other arguments, apart from three: HeapScope of
// foundation/heap/HeapScope.h holds a Ref to the state of its heap, ArenaFrame
// of foundation/core/ArenaFrame.h holds a pointer to its arena, and the source
// of a kernel context of foundation/effects/Ctx.h holds a pointer to a const
// FpScope.  No body can store a borrow of its frame through one of the three.  A
// further member there, or a further branded class with a hidden pointer, must
// keep that true.
template <class Scope>
struct Keeper {
    core::View<int const> note{};
};
template <class Loan>
struct Noted {
    Loan part;
    core::View<int const> note{};
};
template <class Loan>
struct Counted {
    Loan part;
    int count = 0;
};
template <class Captured>
struct Captures {
    Captured captured;
};
template <class Captured>
consteval bool is_capture_refused() {
    return core::detail::stores_borrow_outside_(^^Captures<Captured>, core::detail::BodyForm::unnamed);
}
consteval bool does_a_brand_hide_no_slot() {
    using FrameScope = CRUCIBLE_SCOPE_BRAND;
    using Loan = core::Ref<int const, FrameScope>;
    return is_capture_refused<Keeper<FrameScope>&>() && is_capture_refused<Noted<Loan>&>()
        && is_capture_refused<core::Option<Keeper<FrameScope>>&>() && is_capture_refused<core::Option<Noted<Loan>>&>()
        && is_capture_refused<core::FixedList<Keeper<FrameScope>, 2>&>()
        && is_capture_refused<core::FixedArray<Keeper<FrameScope>, 2>&>()
        && is_capture_refused<core::Record<Keeper<FrameScope>, int>&>()
        && is_capture_refused<core::Option<core::ViewMut<ViewHolder, FrameScope>>&>()
        && is_capture_refused<core::Option<core::Ref<ViewHolder, FrameScope>> const&>()
        && is_capture_refused<core::Atomic<Keeper<FrameScope>*> const&>()
        && is_capture_refused<core::Atomic<Counted<Loan> const*>&>()
        && is_capture_refused<core::View<Counted<Loan> const>&>()
        && is_capture_refused<core::Option<core::Ref<int const, core::ScopedObjectBrand<FrameScope>>>&>();
}
consteval bool does_a_brand_admit_each_right_capture() {
    using FrameScope = CRUCIBLE_SCOPE_BRAND;
    using Loan = core::Ref<int const, FrameScope>;
    return !is_capture_refused<Keeper<FrameScope>>() && !is_capture_refused<Keeper<FrameScope> const&>()
        && !is_capture_refused<core::Option<Keeper<FrameScope>>>()
        && !is_capture_refused<core::Option<Keeper<FrameScope>> const&>()
        && !is_capture_refused<core::Record<Keeper<FrameScope>, int> const&>()
        && !is_capture_refused<core::FixedArray<Keeper<FrameScope>, 2>>() && !is_capture_refused<Counted<Loan>&>()
        && !is_capture_refused<core::Option<Loan>&>()
        && !is_capture_refused<core::Option<core::ViewMut<int, FrameScope>>&>()
        && !is_capture_refused<core::Record<Noted<Loan>, Loan>>()
        && !is_capture_refused<core::Record<Noted<Loan>, Loan> const&>()
        && !is_capture_refused<core::Record<Loan, core::View<int const>> const&>();
}
static_assert(does_a_brand_hide_no_slot());
static_assert(does_a_brand_admit_each_right_capture());

// The test of the namespace walks up through each enclosing class and
// function, and an unnamed namespace and the global namespace are outside the
// base.
static_assert(!::foundation::reflect::is_class_of_the_base_(^^OwnerStash));
static_assert(::foundation::reflect::is_class_of_the_base_(^^core::detail::capture_store_checks::MarkedOwnerOfTheBase));
static_assert(::foundation::reflect::is_class_of_the_base_(^^core::HeapArray<int>));

// The mark synchronized_by_proof of foundation/core/TypeParts.h.  The walk
// trusts it outside the base too, after its check: a class that states
// synchronized{}, with private parts, whose doors give no target that meets
// the target of a borrow slot, and whose results reach no slot.  The stash
// below keeps an Option of a View of long, and its doors take only the key, an
// int by value and an int by reference, so a capture of it by reference
// passes.  The same class with no mark is read member by member, and refuses.
// The fixtures neg_core_proof_mark_* refuse each fact that fails.
class[[= transfer::synchronized{}]][[= core::synchronized_by_proof{}]] ProvenStash {
public:
    class[[= transfer::thread_bound{}]][[= transfer::not_shareable{}]] Key final {
        Key() noexcept {}
        friend class ProvenStash;

    public:
        Key(Key const&) = delete("a key names the one holder of the stash");
        Key& operator=(Key const&) = delete("a key names the one holder of the stash");
        ~Key() = default;
    };

    ProvenStash() = default;
    ProvenStash(ProvenStash const&) = delete("a stash of two threads does not copy");
    ProvenStash& operator=(ProvenStash const&) = delete("a stash of two threads does not copy");

    void add(Key& /*key*/, int step) noexcept { count_ += step; }
    void take(Key& /*key*/, int& out) noexcept { out = count_; }
    [[nodiscard]] int read() const noexcept { return count_; }
    [[nodiscard]] auto doubled() const noexcept { return 2 * count_; }
    [[nodiscard]] Key claim() noexcept {
        if (is_key_claimed_.exchange_acq_rel(true)) core::fatal("a second claim of the key of a stash");
        return Key{};
    }

private:
    core::Atomic<bool> is_key_claimed_{false};
    int count_ = 0;
    core::Option<core::View<long>> held_{};
};
class[[= transfer::synchronized{}]] UnprovenStash {
public:
    class[[= transfer::thread_bound{}]][[= transfer::not_shareable{}]] Key final {
        Key() noexcept {}
        friend class UnprovenStash;

    public:
        Key(Key const&) = delete("a key names the one holder of the stash");
        Key& operator=(Key const&) = delete("a key names the one holder of the stash");
        ~Key() = default;
    };

    UnprovenStash() = default;
    UnprovenStash(UnprovenStash const&) = delete("a stash of two threads does not copy");
    UnprovenStash& operator=(UnprovenStash const&) = delete("a stash of two threads does not copy");

    void add(Key& /*key*/, int step) noexcept { count_ += step; }
    [[nodiscard]] Key claim() noexcept {
        if (is_key_claimed_.exchange_acq_rel(true)) core::fatal("a second claim of the key of a stash");
        return Key{};
    }

private:
    core::Atomic<bool> is_key_claimed_{false};
    int count_ = 0;
    core::Option<core::View<long>> held_{};
};
static_assert(core::detail::type_parts_v<ProvenStash>.states_synchronized_by_proof
              && !core::detail::type_parts_v<UnprovenStash>.states_synchronized_by_proof);
static_assert(!is_stash_refused<ProvenStash>() && is_stash_refused<UnprovenStash>());
static_assert(core::detail::synchronized_by_proof_check_v<ProvenStash>);

// The parts of the check.  The slots of the stash name long.  A reference
// gives its object and each part of it, and a value gives each object behind
// its borrows.  Two targets meet when they are one type, when one is a base of
// the other, or when one is erased.
struct SlotBase {};
struct SlotDerived : SlotBase {
    int count = 0;
};
struct HoldsAViewOfShort {
    core::View<short> view{};
};
consteval bool are_proof_targets_read() {
    using Targets = ::foundation::reflect::TypeNodeList;
    Targets const slots = core::detail::slot_targets_of_(^^ProvenStash);
    bool const has_one_slot = slots.size() == 1 && slots.begin()->type == ^^long;
    Targets const by_value = core::detail::given_targets_(^^int);
    Targets const by_reference = core::detail::given_targets_(^^SlotDerived const&);
    Targets const through_a_view = core::detail::given_targets_(^^HoldsAViewOfShort);
    return has_one_slot && by_value.empty() && by_reference.size() == 3 && through_a_view.size() == 1
        && through_a_view.begin()->type == ^^short;
}
static_assert(are_proof_targets_read());
static_assert(core::detail::targets_meet_(^^SlotBase, ^^SlotDerived)
              && core::detail::targets_meet_(^^SlotDerived, ^^SlotBase));
static_assert(!core::detail::targets_meet_(^^int, ^^long) && core::detail::targets_meet_(^^int, ^^int const));
static_assert(core::detail::targets_meet_(^^char, ^^long) && core::detail::targets_meet_(^^long, ^^void));
static_assert(core::detail::targets_meet_(^^transfer::detail::door_probe_body, ^^long));

// The doors of the check: each member function and member function template
// that is not private, a const one, a static one, a protected one and a
// constructor template too.
class DoorKinds {
public:
    template <class Value>
    explicit DoorKinds(Value /*value*/) noexcept {}
    void write(int /*value*/) noexcept {}
    [[nodiscard]] int peek() const noexcept { return 0; }
    static void reset() noexcept {}

protected:
    void guard() noexcept {}

private:
    void hidden() noexcept {}
};
consteval bool is_constructor_template_a_door() {
    std::meta::info const member = ::foundation::reflect::find_member(
        ^^DoorKinds, std::meta::access_context::unprivileged(),
        [](std::meta::info candidate) { return std::meta::is_constructor_template(candidate); });
    return member != std::meta::info{} && core::detail::is_door_of_proof_mark_(member);
}
static_assert(core::detail::is_door_of_proof_mark_(^^DoorKinds::write)
              && core::detail::is_door_of_proof_mark_(^^DoorKinds::peek)
              && core::detail::is_door_of_proof_mark_(^^DoorKinds::reset));
static_assert(is_constructor_template_a_door());
static_assert(core::detail::is_door_of_proof_mark_(^^DoorKinds::guard)
              && !core::detail::is_door_of_proof_mark_(^^DoorKinds::hidden));

}  // namespace capture_store_outside_checks
