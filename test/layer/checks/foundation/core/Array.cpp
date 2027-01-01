// The compile-time checks of foundation/core/Array.h.

#include <foundation/core/Array.h>

#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Link.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/reflect/Annotation.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::array_checks {

struct NoDefault {
    int value;
    constexpr explicit NoDefault(int from) noexcept : value{from} {}
    [[nodiscard]] friend constexpr bool operator==(NoDefault, NoDefault) noexcept = default;
};

struct Record {
    std::uint64_t key = 0;
    std::uint32_t count = 0;
    std::uint32_t flags = 0;
};

// An array holds its elements and nothing else, and it copies as its
// elements do.
static_assert(sizeof(FixedArray<std::uint32_t, 4>) == 4 * sizeof(std::uint32_t));
static_assert(sizeof(FixedArray<Record, 3>) == 3 * sizeof(Record));
static_assert(std::is_trivially_copyable_v<FixedArray<std::uint64_t, 2>>);
static_assert(std::is_trivially_destructible_v<FixedArray<Record, 3>>);
static_assert(FixedArray<int, 7>::size() == 7);
// The empty base of the doors keeps the bytes of an array of plain elements
// its whole value: each bit is a value bit, and the walks of the base read
// the array as plain.  An array of arrays keeps the size of its elements.
static_assert(std::has_unique_object_representations_v<FixedArray<std::byte, 72>>);
static_assert(BitValid<FixedArray<std::uint64_t, 4>> && DecodableFrom<FixedArray<std::byte, 8>, std::uint64_t>);
static_assert(sizeof(FixedArray<FixedArray<std::uint64_t, 4>, 4>) == 16 * sizeof(std::uint64_t));

// An array has the layout and the alignment of its elements, so a class
// with a fixed layout can hold one, and an alignment specifier on an
// instance reaches the first element.
static_assert(std::is_standard_layout_v<FixedArray<std::int64_t, 5>>);
static_assert(alignof(FixedArray<std::int64_t, 8>) == alignof(std::int64_t));
static_assert(alignof(FixedArray<char, 16>) == 1);

// The gates: no zero count, no array, no const and no reference element.
template <class T, std::size_t N>
concept HasFixedArray = requires { typename FixedArray<T, N>; };
static_assert(HasFixedArray<int, 1> && HasFixedArray<NoDefault, 2>);
static_assert(!HasFixedArray<int, 0>);
static_assert(!HasFixedArray<int const, 2>);
static_assert(!HasFixedArray<int[2], 2>);
static_assert(!HasFixedArray<int&, 2>);

// The default constructor value-initializes each element.  The list
// constructor takes exactly N arguments, and its form of one argument is
// explicit.
static_assert(std::is_default_constructible_v<FixedArray<int, 4>>);
static_assert(!std::is_default_constructible_v<FixedArray<NoDefault, 2>>);
static_assert(std::is_constructible_v<FixedArray<int, 3>, int, int, int>);

// The class of an array asks nothing about the move of its element.  An element can be a
// nested class of the class around the array, and the noexcept of its move is then not yet
// known.  A question at that point gives false, and the compiler keeps that answer.
struct AroundNestedElement {
    struct Element {
        int value = 0;
        Element() noexcept = default;
        Element(Element&& from) noexcept(noexcept(int(from.value))) : value{from.value} {}
        ~Element() {}
    };
    FixedArray<Element, 2> elements{};
};
static_assert(std::is_nothrow_move_constructible_v<AroundNestedElement::Element>);
static_assert(std::is_nothrow_move_constructible_v<AroundNestedElement>);

// An array declares no copy and no move, so it copies as its elements do.  A Link copies
// only from a Link that is not const, and so does an array of Links, and each class with
// such an array.  The check file of foundation/core/BumpArena.h asks the same of an ArenaRun.
struct ArrayChain final {};
struct ArrayNode {
    using brand_type = ArrayChain;
    int value = 0;
};
using Links = FixedArray<Link<ArrayNode, ArrayChain>, 2>;
struct HoldsLinks {
    Links links{};
};
static_assert(std::is_constructible_v<Links, Links&> && std::is_assignable_v<Links&, Links&>);
static_assert(!std::is_copy_constructible_v<Links> && !std::is_copy_assignable_v<Links>);
static_assert(std::is_constructible_v<HoldsLinks, HoldsLinks&> && std::is_assignable_v<HoldsLinks&, HoldsLinks&>);
static_assert(!std::is_constructible_v<FixedArray<int, 3>, int, int>);
static_assert(!std::is_constructible_v<FixedArray<int, 3>, int, int, int, int>);
static_assert(std::is_constructible_v<FixedArray<int, 1>, int>);
static_assert(!std::is_convertible_v<int, FixedArray<int, 1>>);
static_assert(std::is_constructible_v<FixedArray<NoDefault, 2>, NoDefault, NoDefault>);

// The list constructor exists up to max_listed_array_count elements.  A
// larger array has only the default constructor, so its declaration costs no
// parameter for each element.  The fixture neg_core_fixed_array_list_past_bound
// holds the refusal of a list of 257 values.
template <std::size_t... Positions>
[[nodiscard]] consteval FixedArray<int, sizeof...(Positions)> listed_array(std::index_sequence<Positions...>) noexcept {
    return FixedArray<int, sizeof...(Positions)>{static_cast<int>(Positions)...};
}
inline constexpr FixedArray<int, max_listed_array_count> longest_list =
    listed_array(std::make_index_sequence<max_listed_array_count>{});
static_assert(longest_list.at(index<max_listed_array_count - 1>()) == 255);
static_assert(std::is_nothrow_default_constructible_v<FixedArray<Record, 65536>>);
static_assert(!std::is_constructible_v<FixedArray<int, 257>, int>);

// An array of a nested class with default member initializers can be a
// member of the enclosing class, at each count.  The constraint of the default
// constructor sits on FixedArray alone, so the class of the storage reads no
// trait of the element before the compiler reads the initializers.
struct Enclosing {
    struct Nested {
        std::uint32_t count = 0;
        std::uint64_t value = 7;
    };
    FixedArray<Nested, 4> small{};
};
struct LargeEnclosing {
    struct Nested {
        std::uint32_t count = 0;
    };
    FixedArray<Nested, 65536> large{};
};
static_assert(std::is_nothrow_default_constructible_v<Enclosing>);
static_assert(std::is_nothrow_default_constructible_v<LargeEnclosing>);
[[nodiscard]] consteval std::uint64_t nested_value() noexcept {
    Enclosing const enclosing{};
    return enclosing.small.at(index<3>()).value;
}
static_assert(nested_value() == 7);

// No subscript, no pointer and no data() reach an element.
template <class Array>
concept HasSubscript = requires(Array array) { array[0]; };
template <class Array>
concept HasData = requires(Array array) { array.data(); };
static_assert(!HasSubscript<FixedArray<int, 4>&> && !HasData<FixedArray<int, 4>&>);
static_assert(!std::is_convertible_v<FixedArray<int, 4>&, int*>);

// view() of an lvalue gives a View of the const elements, of the fixed extent,
// also for an array that is not const.  A view, a cursor and an element of a
// temporary are refused.
static_assert(std::is_same_v<decltype(std::declval<FixedArray<int, 4>&>().view()), View<int const, 4>>);
static_assert(std::is_same_v<decltype(std::declval<FixedArray<int, 4> const&>().view()), View<int const, 4>>);
template <class Array>
concept ViewsTemporary = requires { std::declval<Array>().view(); };
template <class Array>
concept LoopsOverTemporary = requires { std::declval<Array>().begin(); };
template <class Array>
concept ReadsTemporary = requires { std::declval<Array>().at(std::declval<Index<4>>()); };
static_assert(!ViewsTemporary<FixedArray<int, 4>> && !ViewsTemporary<FixedArray<int, 4> const>);
static_assert(!LoopsOverTemporary<FixedArray<int, 4>> && !ReadsTemporary<FixedArray<int, 4>>);

// A FixedArray lends no run: no member with_mut takes a body, also with a
// key.  The free frame door takes no FixedArray.  The control of each probe
// is a class that lends a run in that form.
struct RunDoorBrand final {};
template <class Array>
concept LendsRun = requires(Array&& array) { static_cast<Array&&>(array).with_mut([](auto) noexcept {}); };
template <class Array>
concept LendsRunWithKey = requires(Array&& array, LoanKey<RunDoorBrand>& key) {
    static_cast<Array&&>(array).with_mut(key, [](auto) noexcept {});
};
struct LendsEachForm final {
    template <class Body>
    void with_mut(Body&& body) & noexcept;
    template <class Body>
    void with_mut(LoanKey<RunDoorBrand>& key, Body&& body) & noexcept;
};
static_assert(LendsRun<LendsEachForm&> && LendsRunWithKey<LendsEachForm&>);
static_assert(!LendsRun<FixedArray<int, 4>&> && !LendsRunWithKey<FixedArray<int, 4>&>);
static_assert(!LendsRun<FixedArray<int, 4> const&> && !LendsRun<FixedArray<int, 4>>);
static_assert(!ArrayFrameOwner<FixedArray<int, 4>> && ArrayFrameOwner<HeapArray<int>>);
// The free frame door takes a HeapArray and a MaskedArray by move: each states
// the friend lend_frame_run_ (MovedFrameOwner).  A FixedArray states none, and
// a const array lends no run.  A class of the base with the same friend takes
// the door, and the same class outside the base does not (at the end of this
// file).
static_assert(MovedFrameOwner<HeapArray<int>> && MovedFrameOwner<MaskedArray<int>>);
static_assert(!MovedFrameOwner<FixedArray<int, 4>> && !MovedFrameOwner<HeapArray<int> const>);
struct InsideFrameOwner {
    using element_type = int;
    template <class Key, class Lend>
    friend constexpr decltype(auto) lend_frame_run_(Key const& /*key*/, InsideFrameOwner& /*owner*/,
                                                    Lend&& lend) noexcept {
        return static_cast<Lend&&>(lend)(View<int>{});
    }
};
static_assert(MovedFrameOwner<InsideFrameOwner>);
// The door takes an owner that owns its run alone (OwnsLentRun): HeapArray and
// MaskedArray do not copy, and a copy of a class with no address, as above,
// copies its run.  A borrow in an element is a part of the run, so an owner of
// Views passes.  An element that reaches its own type through a borrow does
// not.
static_assert(OwnsLentRun<HeapArray<int>> && OwnsLentRun<MaskedArray<int>> && OwnsLentRun<InsideFrameOwner>);
static_assert(OwnsLentRun<HeapArray<Box<int>>> && MovedFrameOwner<HeapArray<View<int const>>>);
struct ChainElement {
    View<ChainElement> rest{};
};
static_assert(LendsFrameRun<HeapArray<ChainElement>> && !OwnsLentRun<HeapArray<ChainElement>>);
static_assert(!detail::reaches_own_element_<Box<int>>() && detail::reaches_own_element_<ChainElement>());
// The element door with no key lends an element that a body reads, and an
// element that two threads can write at the same time.  A temporary lends
// nothing.
template <class Array>
concept ReadsElement =
    requires(Array&& array) { static_cast<Array&&>(array).with_element(index<0>(), [](int const&) noexcept {}); };
template <class Array, class Element>
concept WritesElement = requires(Array&& array, void (&body)(Element&) noexcept) {
    static_cast<Array&&>(array).with_element(index<0>(), body);
};
static_assert(ReadsElement<FixedArray<int, 4>&> && ReadsElement<FixedArray<int, 4> const&>
              && !ReadsElement<FixedArray<int, 4>>);
static_assert(!WritesElement<FixedArray<int, 4>&, int>);
static_assert(WritesElement<FixedArray<Atomic<int>, 4>&, Atomic<int>>);

// The value doors: an array has them as an lvalue that is not const.  set and
// exchange take the element, and the doors of the run take an element that
// copies as its bytes.
struct ValueDoorBrand final {};
template <class Array>
concept SetsElement = requires(Array&& array) { static_cast<Array&&>(array).set(index<0>(), 2); };
template <class Array>
concept ExchangesElement =
    requires(Array&& array) { static_cast<void>(static_cast<Array&&>(array).exchange(index<0>(), 2)); };
template <class Array>
concept UpdatesElement =
    requires(Array&& array) { static_cast<Array&&>(array).update(index<0>(), [](int&) noexcept {}); };
template <class Array>
concept FillsRun = requires(Array&& array) { static_cast<Array&&>(array).fill(2); };
template <class Array>
concept CopiesRun =
    requires(Array&& array, View<int const, 4> source) { static_cast<Array&&>(array).copy_from(source); };
template <class Array>
concept CopiesWindow = requires(Array&& array, View<int const> source) {
    static_cast<void>(static_cast<Array&&>(array).copy_window(0, source));
};
template <class Array>
concept CopiesPrefix = requires(Array&& array, Ranged<0, 3> start, View<int const> source) {
    static_cast<void>(static_cast<Array&&>(array).copy_prefix_at(start, source));
};
template <class Array>
concept SwapsArrays =
    requires(Array&& array, std::remove_cvref_t<Array>& other) { static_cast<Array&&>(array).swap(other); };
template <class Array>
concept HasValueDoors = SetsElement<Array> && ExchangesElement<Array> && UpdatesElement<Array> && FillsRun<Array>
                     && CopiesRun<Array> && CopiesWindow<Array> && CopiesPrefix<Array> && SwapsArrays<Array>;
template <class Array>
concept HasNoValueDoor = !SetsElement<Array> && !ExchangesElement<Array> && !UpdatesElement<Array> && !FillsRun<Array>
                      && !CopiesRun<Array> && !CopiesWindow<Array> && !CopiesPrefix<Array> && !SwapsArrays<Array>;
// copy_prefix_at takes a start that a Ranged proves below the count: a raw
// number and a Ranged that reaches the count give no call.
template <class Array, class Start>
concept CopiesPrefixAt = requires(Array& array, Start start, View<int const> source) {
    static_cast<void>(array.copy_prefix_at(start, source));
};
static_assert(CopiesPrefixAt<FixedArray<int, 4>, Ranged<0, 3>> && CopiesPrefixAt<FixedArray<int, 4>, Ranged<1, 2>>
              && CopiesPrefixAt<FixedArray<int, 4>, Index<4>>);
static_assert(!CopiesPrefixAt<FixedArray<int, 4>, std::size_t> && !CopiesPrefixAt<FixedArray<int, 4>, Ranged<0, 4>>);
static_assert(HasValueDoors<FixedArray<int, 4>&>);
static_assert(HasNoValueDoor<FixedArray<int, 4> const&> && HasNoValueDoor<FixedArray<int, 4>>);

// The copies run in a constant evaluation, also when the source is a View of the
// array and overlaps the window.
[[nodiscard]] consteval bool copies_into_an_array() {
    FixedArray<int, 4> const source{1, 2, 3, 4};
    FixedArray<int, 4> whole{};
    whole.copy_from(source.view());
    FixedArray<int, 4> shifted{1, 2, 3, 4};
    View<int const> const run{shifted.view()};
    bool const is_copied = shifted.copy_window(1, run.window(0, 3).expect("three elements")).is_ok();
    bool const is_refused = shifted.copy_window(2, run.window(0, 3).expect("three elements")).is_err();
    FixedArray<int, 4> cut{};
    Index<4> const start = index<2>();
    std::size_t const count = cut.copy_prefix_at(start, source.view()).raw();
    return whole == source && is_copied && is_refused && shifted == FixedArray<int, 4>{1, 1, 2, 3} && count == 2
        && cut == FixedArray<int, 4>{0, 0, 1, 2};
}
static_assert(copies_into_an_array());
// The four doors that copy or fill bytes refuse an element that is no
// CopyElement, such as a class with a gap.  set still takes it, because it
// assigns the element.
struct WithGap {
    std::uint8_t tag = 0;
    std::uint32_t word = 0;
};
template <class Array, class T>
concept HasNoByteDoor =
    !requires(Array& array, T const& value) { array.fill(value); }
    && !requires(Array& array, View<T const, 4> source) { array.copy_from(source); }
    && !requires(Array& array, View<T const> source) { array.copy_window(0, source); }
    && !requires(Array& array, Ranged<0, 3> start, View<T const> source) { array.copy_prefix_at(start, source); };
static_assert(HasNoByteDoor<FixedArray<WithGap, 4>, WithGap> && !HasNoByteDoor<FixedArray<int, 4>, int>);
static_assert(requires(FixedArray<WithGap, 4>& array, WithGap const& value) { array.set(index<0>(), value); });
// swap exchanges the elements of two arrays of one type, element by element.
// It takes the second array by its name, an element that moves, and no array
// of a different count.  The same array two times is no change.
template <class Array, class Other>
concept SwapsWith = requires(Array& array, Other&& other) { array.swap(static_cast<Other&&>(other)); };
static_assert(SwapsWith<FixedArray<int, 4>, FixedArray<int, 4>&>);
static_assert(!SwapsWith<FixedArray<int, 4>, FixedArray<int, 4>>
              && !SwapsWith<FixedArray<int, 4>, FixedArray<int, 8>&>);
static_assert(!SwapsWith<FixedArray<int, 4>, FixedArray<int, 4> const&>);
static_assert(!SwapsArrays<FixedArray<Atomic<int>, 4>&>, "an element that does not move has no swap");
static_assert(SwapsArrays<FixedArray<HeapArray<int>, 2>&>, "an element that only moves has the swap");
static_assert(noexcept(std::declval<FixedArray<int, 4>&>().swap(std::declval<FixedArray<int, 4>&>())));
consteval bool swap_exchanges_two_arrays() {
    FixedArray<int, 3> left{1, 2, 3};
    FixedArray<int, 3> right{4, 5, 6};
    left.swap(right);
    FixedArray<int, 3>& same = left;
    left.swap(same);
    FixedArray<int, 1> one{7};
    FixedArray<int, 1> other{8};
    one.swap(other);
    return left == (FixedArray<int, 3>{4, 5, 6}) && right == (FixedArray<int, 3>{1, 2, 3}) && one.at(index<0>()) == 8
        && other.at(index<0>()) == 7;
}
static_assert(swap_exchanges_two_arrays());
// The update door takes an element that copies and moves with no throw, also
// in constant evaluation and for an element with no assignment.  copy_from
// runs in constant evaluation too.
struct NoAssignment {
    int value = 0;
    constexpr NoAssignment() noexcept = default;
    constexpr NoAssignment(NoAssignment const&) noexcept = default;
    NoAssignment& operator=(NoAssignment const&) = delete("an element of the check has no assignment");
};
static_assert(UpdatableElement<int> && UpdatableElement<NoAssignment> && !UpdatableElement<HeapArray<int>>);
// An element whose end or move is code puts its copy back only with a nothrow
// assignment, because the code would run while the slot holds no element.
struct EndsWithCode {
    constexpr EndsWithCode() noexcept = default;
    constexpr EndsWithCode(EndsWithCode const&) noexcept = default;
    EndsWithCode& operator=(EndsWithCode const&) = delete("an element of the check has no assignment");
    constexpr ~EndsWithCode() {}
};
struct MovesWithCode {
    constexpr MovesWithCode() noexcept = default;
    constexpr MovesWithCode(MovesWithCode const&) noexcept = default;
    constexpr MovesWithCode(MovesWithCode&&) noexcept {}
    MovesWithCode& operator=(MovesWithCode const&) = delete("an element of the check has no assignment");
};
struct AssignedWithCode {
    constexpr AssignedWithCode() noexcept = default;
    constexpr AssignedWithCode(AssignedWithCode const&) noexcept {}
    constexpr AssignedWithCode& operator=(AssignedWithCode const&) noexcept { return *this; }
    constexpr ~AssignedWithCode() {}
};
static_assert(CopiedOutElement<EndsWithCode> && !PutBackElement<EndsWithCode> && !UpdatableElement<EndsWithCode>);
static_assert(CopiedOutElement<MovesWithCode> && !PutBackElement<MovesWithCode> && !UpdatableElement<MovesWithCode>);
static_assert(UpdatableElement<AssignedWithCode>);
// An element with no assignment whose move and end are not trivial and run no
// code of a caller, as a class of an owner and a const member, puts back: the
// end of the element in its slot and the start of the next one run no such code
// (MoveRunsCode and EndRunsCode of foundation/core/Owner.h).
struct OwnsAndAssignsNothing {
    HeapArray<int> rows{};
    int const level = 0;
};
static_assert(!std::is_nothrow_move_assignable_v<OwnsAndAssignsNothing>);
static_assert(!std::is_trivially_move_constructible_v<OwnsAndAssignsNothing>);
static_assert(!MoveRunsCode<OwnsAndAssignsNothing> && !EndRunsCode<OwnsAndAssignsNothing>);
static_assert(PutBackElement<OwnsAndAssignsNothing> && !CopiedOutElement<OwnsAndAssignsNothing>);
[[nodiscard]] consteval int update_and_copy() {
    FixedArray<int, 4> numbers{1, 2, 3, 4};
    int const given = numbers.update(index<1>(), [](int& number) noexcept {
        number *= 10;
        return number + 1;
    });
    FixedArray<NoAssignment, 2> elements{};
    elements.update(index<1>(), [](NoAssignment& element) noexcept { element.value = 7; });
    FixedArray<int, 4> copied{};
    copied.copy_from(numbers.view());
    return given + copied.at(index<1>()) + elements.at(index<1>()).value;
}
static_assert(update_and_copy() == 21 + 20 + 7);
// The frame of the update door holds a reference to the slot and a copy of
// the element.  With the test oracles, the frame of a trivially copyable
// element also holds the bytes of the element at the start of the call.  Each
// other frame holds no byte of the oracle, in each build.
inline constexpr std::size_t update_oracle_bytes = ::foundation::has_test_oracles ? sizeof(std::uint64_t) : 0;
static_assert(sizeof(UpdateFrame<std::uint64_t>) == 2 * sizeof(void*) + update_oracle_bytes);
static_assert(sizeof(UpdateFrame<int>) == 2 * sizeof(void*));
static_assert(sizeof(UpdateFrame<AssignedWithCode>) == 2 * sizeof(void*));
static_assert(sizeof(HeapUpdateFrame<std::uint64_t, HeapArray<std::uint64_t>, std::size_t>)
              == 3 * sizeof(void*) + update_oracle_bytes);
static_assert(sizeof(HeapUpdateFrame<int, HeapArray<int>, std::size_t>) == 3 * sizeof(void*));
static_assert(std::is_move_constructible_v<FixedArray<HeapArray<int>, 2>>);

// build_fixed_array gives the array alone for a body that gives void, and a
// Record of the result and the array for each other body.
using GivesNoResult = decltype([](auto) noexcept {});
using GivesRunSize = decltype([](auto run) noexcept { return run.size(); });
static_assert(std::is_same_v<decltype(build_fixed_array<int, 4>(std::declval<GivesNoResult>())), FixedArray<int, 4>>);
static_assert(std::is_same_v<decltype(build_fixed_array<int, 4>(std::declval<GivesRunSize>())),
                             ::foundation::core::Record<std::size_t, FixedArray<int, 4>>>);

// The body of build_fixed_array could write the array through a reference, a
// pointer, a Ref or a View to an object that is not const and that holds the
// array by value, at each depth of what the body reaches.  A const borrow, an
// array of another type, a copy of the array and a borrow of an element pass.
struct Nested {
    int first = 0;
    Option<FixedArray<int, 4>> part{};
};
struct ConstHolder {
    int first = 0;
    FixedArray<int, 4> const array{};
};
struct MutableHolder {
    int first = 0;
    mutable FixedArray<int, 4> array{};
};
template <class Held>
struct WrapsHeld {
    Held held{};
};
struct OtherArray {
    FixedArray<int, 5> five{};
};
template <class Part>
struct BodyWith {
    Part part{};
    void operator()(auto) const noexcept {}
};
template <class Part>
struct BodyInBody {
    BodyWith<Part> inner;
    void operator()(auto) const noexcept {}
};
template <class Part>
concept MayBuild = BuildsUnnamedArray<BodyWith<Part>, int, 4>;
static_assert(!MayBuild<FixedArray<int, 4>&> && !MayBuild<FixedArray<int, 4>*> && !MayBuild<Nested&>);
static_assert(!MayBuild<Ref<FixedArray<int, 4>, ValueDoorBrand>> && !MayBuild<View<FixedArray<int, 4>>>);
static_assert(!BuildsUnnamedArray<BodyInBody<Nested&>, int, 4>);
static_assert(MayBuild<FixedArray<int, 4> const&> && MayBuild<FixedArray<int, 4>> && MayBuild<Nested const&>);
static_assert(MayBuild<OtherArray&> && MayBuild<int&> && MayBuild<View<int>> && MayBuild<FixedArray<int, 4> const*>);
// The gate judges a place by its const.  A const array member is no writer
// behind a reference that is not const, and a mutable array member is one
// behind a const reference.
static_assert(MayBuild<ConstHolder&> && !MayBuild<MutableHolder const&> && MayBuild<WrapsHeld<Nested> const&>);
// The gate reads the target of a borrow by its members, each element of an
// array that the body holds, and a holder behind two steps.
static_assert(!MayBuild<View<WrapsHeld<FixedArray<int, 4>>>> && !MayBuild<WrapsHeld<Nested* [2]>>);
static_assert(!MayBuild<WrapsHeld<Nested*>&> && !MayBuild<Nested**>);
// The gate asks first for each array type that the door can build: a
// FixedArray.  A body that writes an array of a different type passes through
// the walk for its own array type.
static_assert(std::is_convertible_v<FixedArray<int, 4>*, detail::BuiltArrayTest>
              && std::is_convertible_v<FixedArray<Nested, 2>*, detail::BuiltArrayTest>);
static_assert(!std::is_convertible_v<Nested*, detail::BuiltArrayTest>
              && !std::is_convertible_v<int*, detail::BuiltArrayTest>);
static_assert(MayBuild<FixedArray<int, 5>&> && !MayBuild<WrapsHeld<FixedArray<int, 4>>&>);

// The value door build_at: the element at a proven index becomes the value
// of fn(args...), built in its place.  fn holds no state: a function, a
// pointer to a function, or a lambda with no capture.  No argument names
// the array or an element of it, at each depth that it holds by value, as a
// reference to an owner of the array does.  A value of the element type is a
// copy.  A const array and a temporary array have no value door.
struct Slot {
    int value = 0;
    int twice = 0;
};
using Slots = FixedArray<Slot, 4>;
struct SlotOwner {
    Slots slots{};
};
struct SlotsByReference {
    Slots& slots;
};
struct Unrelated {
    int seed = 0;
};
// The brand of the Refs of the checks below.
struct SlotBrand final {};
[[nodiscard]] constexpr Slot make_slot(int value) noexcept { return Slot{.value = value, .twice = 2 * value}; }
using MakesSlot = decltype([](int value) noexcept { return Slot{.value = value, .twice = 2 * value}; });
using MakesSlotWithState = decltype([seed = 1](int value) noexcept { return Slot{.value = value + seed, .twice = 0}; });
// The elements whose result goes into the slot after the function returned, and
// the elements whose result takes the slot while the function runs.
struct ThreeWords {
    std::size_t first = 0;
    std::size_t second = 0;
    std::size_t third = 0;
};
struct CopiesByCode {
    int value = 0;
    CopiesByCode() noexcept = default;
    CopiesByCode(CopiesByCode const& other) noexcept : value{other.value} {}
    CopiesByCode& operator=(CopiesByCode const&) noexcept = default;
};
static_assert(BuiltBesideItsSlot<Slot> && BuiltBesideItsSlot<View<Slot const>> && BuiltBesideItsSlot<int>);
static_assert(!BuiltBesideItsSlot<ThreeWords> && !BuiltBesideItsSlot<CopiesByCode>);
using CopiesSlot =
    decltype([](auto const& from) noexcept { return Slot{.value = 1, .twice = sizeof(from) > 0 ? 1 : 0}; });
using GivesInt = decltype([](int value) noexcept { return value; });
using MayThrow = decltype([](int value) { return Slot{.value = value, .twice = 0}; });
template <class Array, class Fn, class... Args>
concept BuildsAt = requires(Array&& array, Fn&& fn, Args&&... args) {
    static_cast<Array&&>(array).build_at(index<0>(), static_cast<Fn&&>(fn), static_cast<Args&&>(args)...);
};
static_assert(BuildsAt<Slots&, MakesSlot, int> && BuildsAt<Slots&, decltype(make_slot)&, int>
              && BuildsAt<Slots&, decltype(&make_slot), int>);
static_assert(!BuildsAt<Slots&, MakesSlotWithState, int>);
static_assert(!BuildsAt<Slots const&, MakesSlot, int> && !BuildsAt<Slots, MakesSlot, int>);
static_assert(!BuildsAt<Slots&, GivesInt, int> && !BuildsAt<Slots&, MayThrow, int>);
// A const reference to an element passes: the function reads it before the
// slot changes.  A writable reference to an element is refused.
static_assert(BuildsAt<Slots&, CopiesSlot, Slot const&> && !BuildsAt<Slots&, CopiesSlot, Slot&>);
static_assert(!BuildsAt<Slots&, CopiesSlot, Slots&> && !BuildsAt<Slots&, CopiesSlot, Slots const&>);
static_assert(!BuildsAt<Slots&, CopiesSlot, Slot const*> && !BuildsAt<Slots&, CopiesSlot, Slots*>);
static_assert(!BuildsAt<Slots&, CopiesSlot, View<Slot const>>
              && !BuildsAt<Slots&, CopiesSlot, Ref<Slots const, SlotBrand>>);
static_assert(!BuildsAt<Slots&, CopiesSlot, SlotOwner&> && !BuildsAt<Slots&, CopiesSlot, Ref<SlotOwner, SlotBrand>>);
static_assert(!BuildsAt<Slots&, CopiesSlot, SlotsByReference const&>);
static_assert(BuildsAt<Slots&, CopiesSlot, Unrelated const&> && BuildsAt<Slots&, CopiesSlot, FixedArray<Slot, 2>&>);
// A value of the element type and a value of the array type are copies.  A
// const value counts as a reference: a move of a read of the array gives one.
// So a const value of the element type passes, as a const reference does, and
// a const value of the array type is refused.
static_assert(BuildsAt<Slots&, CopiesSlot, Slot> && BuildsAt<Slots&, CopiesSlot, Slots>);
static_assert(BuildsAt<Slots&, CopiesSlot, Slot const> && !BuildsAt<Slots&, CopiesSlot, Slots const>);

// The walk of the arguments of build_at (ReachesArrayPart), one argument type
// at a time.  reaches is true when the gate refuses the argument.
template <class Held>
struct Holds {
    Held held{};
};
struct SlotPair {
    Slot left{};
    Slot right{};
};
struct DeepOwner {
    SlotOwner owner{};
};
struct HoldsLong {
    long count = 0;
};
struct HoldsUnrelated {
    Unrelated inner{};
    long count = 0;
};
using Ints = FixedArray<int, 4>;
template <class Given>
inline constexpr bool reaches = !ArgumentsReachNoArrayPart<Slots, Given>;
template <class Given>
inline constexpr bool reaches_int = !ArgumentsReachNoArrayPart<Ints, Given>;
// A reference, a pointer or a borrow of the element or of the array.
static_assert(reaches<Slot&> && !reaches<Slot const&> && reaches<Slot*> && reaches<Slot const*>);
static_assert(reaches<View<Slot>> && reaches<View<Slot const>> && reaches<Ref<Slot, SlotBrand>>);
static_assert(reaches<ViewMut<Slot, SlotBrand>> && reaches<Slots&> && reaches<Slots const&> && reaches<Slots*>);
static_assert(reaches<RefMut<Slot, SlotBrand>> && reaches<Link<Slot, SlotBrand>> && reaches<Slot (&)[2]>);
// An owner of the array behind a reference, a pointer or a borrow, at each
// depth that it holds by value.
static_assert(reaches<SlotOwner&> && reaches<SlotOwner*> && reaches<View<SlotOwner>>);
static_assert(reaches<Ref<SlotOwner, SlotBrand>> && reaches<Ref<SlotOwner, SlotBrand>&> && reaches<DeepOwner&>);
static_assert(reaches<Holds<SlotOwner>&> && reaches<Holds<DeepOwner> const&> && reaches<Holds<Slots&>&>);
// A pointer or a reference member of the element or the array type, at each
// depth that a value holds it.
static_assert(reaches<Holds<Slot*>> && reaches<Holds<Slot*>&> && reaches<Holds<Holds<Slot const*>>>);
static_assert(reaches<Slot**> && reaches<Box<Slot>&> && reaches<Holds<Slots*>>);
// A value is a copy, at each depth.  A class with a part of the element type
// holds no element of the array, also behind a reference.
static_assert(!reaches<Slot> && !reaches<Slots> && !reaches<Holds<Slots>> && !reaches<Holds<SlotOwner>>);
static_assert(!reaches<SlotPair&> && !reaches<Holds<Slot>&> && !reaches<Option<Slot>&> && !reaches<Slot[2]>);
static_assert(!reaches<FixedList<Slot, 8>&> && !reaches<Unrelated&> && !reaches<int> && !reaches<int&>);
// The walk tests the target of a pointer of a part by its type, and opens no
// class behind it: an owner of the array behind such a pointer passes.
static_assert(!reaches<Holds<SlotOwner*>&> && !reaches<Holds<Ref<SlotOwner, SlotBrand>>> && !reaches<SlotOwner**>);
// An element of a leaf type.  A value of it, and a class with a part of it,
// pass.  A reference, a pointer and a borrow of it are hits.
static_assert(reaches_int<int&> && !reaches_int<int const&> && !reaches_int<int const> && reaches_int<View<int>>);
static_assert(reaches_int<Holds<int*>> && reaches_int<Holds<int const&>&> && reaches_int<Holds<Ints>&>);
static_assert(!reaches_int<int> && !reaches_int<long> && !reaches_int<Unrelated&> && !reaches_int<Slot&>);
static_assert(!reaches_int<Unrelated*> && !reaches_int<HoldsLong&> && !reaches_int<HoldsUnrelated&>);
static_assert(!reaches_int<Holds<Ints>> && !reaches_int<Holds<long*>>);
static_assert(BuildsAt<Ints&, GivesInt, int> && BuildsAt<Ints&, GivesInt, int const&>);
static_assert(!BuildsAt<Ints&, GivesInt, int&>);

// The arguments that build_at reads into its frame before an element takes its
// slot while the function runs: a const reference of the type of a part of the
// element, at each depth.  An element built beside its slot reads none.
struct WideRecord {
    ThreeWords words{};
    Unrelated inner{};
};
struct CopiedByCode {
    CopiesByCode part{};
    std::size_t first = 0;
    std::size_t second = 0;
};
static_assert(ReadBeforeBuild<ThreeWords, std::size_t const&> && ReadBeforeBuild<ThreeWords, std::size_t const>);
static_assert(ReadBeforeBuild<WideRecord, int const&> && ReadBeforeBuild<WideRecord, ThreeWords const&>);
static_assert(ReadBeforeBuild<WideRecord, Unrelated const&> && ReadBeforeBuild<CopiedByCode, CopiesByCode const&>);
static_assert(!ReadBeforeBuild<ThreeWords, std::size_t> && !ReadBeforeBuild<ThreeWords, std::size_t&>);
static_assert(!ReadBeforeBuild<ThreeWords, int const&> && !ReadBeforeBuild<Slot, int const&>);
static_assert(ArgumentsReadBeforeBuild<WideRecord, int const&, long const&, Unrelated const&>);

// An element borrows no value that the door reads into its frame.  It can borrow an argument that the door
// does not read, and an element of two words is built before its slot changes, so the door reads none.
struct NumberBrand final {};
struct NamesItsNumber {
    std::size_t number = 0;
    std::size_t count = 0;
    Option<Ref<std::size_t const, NumberBrand>> source{};
};
struct NamesItsNumberOnly {
    Option<Ref<std::size_t const, NumberBrand>> source{};
};
static_assert(!BorrowsNoReadArgument<NamesItsNumber, std::size_t const&>);
static_assert(!BorrowsNoReadArgument<NamesItsNumber, int, std::size_t const&>);
static_assert(BorrowsNoReadArgument<NamesItsNumber, std::size_t&> && BorrowsNoReadArgument<NamesItsNumber, int const&>);
static_assert(BorrowsNoReadArgument<NamesItsNumberOnly, std::size_t const&>);
static_assert(BorrowsNoReadArgument<ThreeWords, std::size_t const&, ThreeWords const&>);
static_assert(!ArgumentsReadBeforeBuild<CopiedByCode, int, CopiesByCode const&>);
static_assert(ArgumentsReadBeforeBuild<CopiedByCode, CopiesByCode&> && ArgumentsReadBeforeBuild<Slot, Slot const&>);
// The element type itself is read before the build, and an element whose
// copy runs code is refused by its const reference.
static_assert(ReadBeforeBuild<ThreeWords, ThreeWords const&> && ReadBeforeBuild<WideRecord, WideRecord const>);
static_assert(!ReadBeforeBuild<Slot, Slot const&> && !ArgumentsReadBeforeBuild<CopiedByCode, CopiedByCode const&>);
using MakesWide = decltype([](auto const& from) noexcept {
    return WideRecord{.words = {}, .inner = {.seed = sizeof(from) > 0 ? 1 : 0}};
});
using MakesCopied = decltype([](auto const& from) noexcept {
    CopiedByCode made{};
    made.first = sizeof(from);
    return made;
});
static_assert(BuildsAt<FixedArray<WideRecord, 2>&, MakesWide, int const&>);
static_assert(BuildsAt<FixedArray<CopiedByCode, 2>&, MakesCopied, std::size_t const&>);
static_assert(!BuildsAt<FixedArray<CopiedByCode, 2>&, MakesCopied, CopiesByCode const&>);
static_assert(!BuildsAt<FixedArray<CopiedByCode, 2>&, MakesCopied, CopiedByCode const&>);
static_assert(BuildsAt<FixedArray<WideRecord, 2>&, MakesWide, WideRecord const&>);

// at takes an Index<N> or a constant index below N, and an Index of a
// different count does not convert down.
template <class Array, class Proof>
concept ReadsAt = requires(Array& array, Proof proof) { array.at(proof); };
static_assert(ReadsAt<FixedArray<int, 4>, Index<4>> && ReadsAt<FixedArray<int, 4>, StaticIndex<3>>);
static_assert(ReadsAt<FixedArray<int, 4>, Index<2>>);
static_assert(!ReadsAt<FixedArray<int, 4>, StaticIndex<4>>);
static_assert(!ReadsAt<FixedArray<int, 4>, Index<8>>);
static_assert(!ReadsAt<FixedArray<int, 4>, std::size_t>);

// The elements in a constant evaluation.
[[nodiscard]] consteval int sum_of(FixedArray<int, 4> const& array) noexcept {
    int total = 0;
    for (int const value : array) {
        total += value;
    }
    return total;
}

static_assert(sum_of(FixedArray<int, 4>{}) == 0);
static_assert(sum_of(FixedArray<int, 4>{1, 2, 3, 4}) == 10);
static_assert(FixedArray<int, 3>{4, 5, 6} == FixedArray<int, 3>{4, 5, 6});
static_assert(!(FixedArray<int, 3>{4, 5, 6} == FixedArray<int, 3>{4, 5, 7}));
static_assert(FixedArray<NoDefault, 2>{NoDefault{1}, NoDefault{2}}
              == FixedArray<NoDefault, 2>{NoDefault{1}, NoDefault{2}});

// The View of an array reads each element at its proven index.
[[nodiscard]] consteval int view_reads() noexcept {
    FixedArray<int, 4> array{7, 8, 9, 10};
    View<int const, 4> const elements = array.view();
    int total = 0;
    for (Index<4> const position : elements.indices()) {
        total += elements.at(position);
    }
    return total + elements.at(index<3>());
}
static_assert(view_reads() == 7 + 8 + 9 + 10 + 10);

// get reads below the count and gives no value at the count, in a constant
// evaluation too.
[[nodiscard]] consteval int get_reads() noexcept {
    FixedArray<int, 3> array{5, 6, 7};
    int total = *array.get(2).expect("2 is below 3");
    array.set(index<0>(), 1);
    total += array.at(index<0>());
    return array.get(3).is_none() ? total : -1;
}
static_assert(get_reads() == 8);

// enumerate() gives a Record of the proven index and a Ref to the element.
// Only a View of a fixed extent and a FixedArray have indices(), so only
// they have enumerate().  The loop of a temporary array is refused.
template <class Elements>
concept Enumerates = requires(Elements& elements) { elements.enumerate(); };
template <class Array>
concept EnumeratesTemporary = requires { std::declval<Array>().enumerate(); };
static_assert(Enumerates<View<int, 4>> && Enumerates<FixedArray<int, 4>> && Enumerates<FixedArray<int, 4> const>);
static_assert(!Enumerates<View<int>> && !Enumerates<HeapArray<int>>);
static_assert(!EnumeratesTemporary<FixedArray<int, 4>> && !EnumeratesTemporary<FixedArray<int, 4> const>);

// The target of a Ref of each brand.  Each call of enumerate() or zip gives
// its Refs a fresh brand, so a check reads the parts of a pair and the
// target of each Ref, and never names the brand.
template <class R>
struct RefTargetOf;
template <class T, class Brand>
struct RefTargetOf<Ref<T, Brand>> {
    using type = T;
};
template <class R>
using ref_target_t = typename RefTargetOf<R>::type;

// The aliases are local to the body, so no fresh brand leaves the scope of
// its call.  zip of two walks of one fixed extent gives the loop, and a pair
// holds two pointers.  When a walk has a dynamic extent, try_zip gives a
// Result (enumerate_and_zip).  The fixture neg_core_zip_different_fixed_extents
// holds the refusal of two different fixed extents.
[[nodiscard]] consteval bool pairs_hold_an_index_and_refs() noexcept {
    using ConstEnumeratedPair = decltype(*std::declval<FixedArray<int, 4> const&>().enumerate().begin());
    using EnumeratedPair = decltype(*std::declval<View<int, 4>>().enumerate().begin());
    using Zipped = decltype(std::declval<View<int, 4>>().walk().zip(std::declval<View<long const, 4>>().walk()));
    using ZippedPair = decltype(*std::declval<Zipped const&>().begin());
    using ::foundation::reflect::pack_at_t;
    return std::is_same_v<pack_at_t<0, typename ConstEnumeratedPair::types>, Index<4>>
        && std::is_same_v<ref_target_t<pack_at_t<1, typename ConstEnumeratedPair::types>>, int const>
        && std::is_same_v<ref_target_t<pack_at_t<1, typename EnumeratedPair::types>>, int>
        && std::is_same_v<ref_target_t<pack_at_t<0, typename ZippedPair::types>>, int>
        && std::is_same_v<ref_target_t<pack_at_t<1, typename ZippedPair::types>>, long const>
        && sizeof(ZippedPair) == 2 * sizeof(void*);
}
static_assert(pairs_hold_an_index_and_refs());

// enumerate and zip in a constant evaluation.
[[nodiscard]] consteval int enumerate_and_zip() noexcept {
    FixedArray<int, 4> const weights{1, 2, 3, 4};
    FixedArray<int, 4> const values = build_fixed_array<int, 4>([](auto run) noexcept {
        for (auto const [position, element] : run.view().enumerate()) {
            auto writer = run.get_mut(position.raw()).expect("the position is below the count");
            *writer = *element + static_cast<int>(position.raw()) + 10;
        }
    });
    int total = 0;
    for (auto const [weight, value] : weights.view().walk().zip(values.view().walk())) {
        total += *weight * *value;
    }
    View<int const> const head = values.view().window(0, 2).expect("two elements fit");
    return total + (head.walk().try_zip(weights.view().walk()).is_err() ? 1 : 0);
}
static_assert(enumerate_and_zip() == 1 * 10 + 2 * 11 + 3 * 12 + 4 * 13 + 1);

// Two calls of enumerate() or zip give two fresh brands, so a Ref of one
// loop is not a Ref of the other loop.
[[nodiscard]] consteval bool two_calls_give_two_brands() noexcept {
    FixedArray<int, 2> const values{1, 2};
    auto const first_loop = values.enumerate();
    auto const second_loop = values.enumerate();
    auto const first_pairs = values.view().walk().zip(values.view().walk());
    auto const second_pairs = values.view().walk().zip(values.view().walk());
    return !std::same_as<decltype(first_loop), decltype(second_loop)>
        && !std::same_as<decltype(first_pairs), decltype(second_pairs)>;
}
static_assert(two_calls_give_two_brands());

// A HeapArray holds a pointer and a count.  It moves, it does not copy, and
// the allocation capability is the first argument of its one door.
struct OtherTag final {
    using grants_allocation = void;
};
struct MoveOnlyElement final {
    MoveOnlyElement() noexcept = default;
    MoveOnlyElement(MoveOnlyElement&&) noexcept = default;
    MoveOnlyElement(MoveOnlyElement const&) = delete;
};
static_assert(sizeof(HeapArray<std::uint32_t>) == 2 * sizeof(std::size_t));
static_assert(sizeof(HeapArray<std::uint8_t, Alloc, 4096>) == 2 * sizeof(std::size_t));
static_assert(std::is_nothrow_move_constructible_v<HeapArray<int>>
              && std::is_nothrow_move_assignable_v<HeapArray<int>>);
static_assert(!std::is_copy_constructible_v<HeapArray<int>> && !std::is_copy_assignable_v<HeapArray<int>>);
static_assert(!std::is_trivially_copyable_v<HeapArray<int>>);
static_assert(CanMintHeapArray<int, alignof(int), Alloc>);
static_assert(!CanMintHeapArray<int, alignof(int), OtherTag>);
static_assert(!CanMintHeapArray<MoveOnlyElement, alignof(MoveOnlyElement), Alloc>);
static_assert(!CanMintHeapArray<int, 3, Alloc>);
static_assert(!CanMintHeapArray<std::uint64_t, 4, Alloc>);
static_assert(!::foundation::linear::is_linear_v<HeapArray<int>>);

// A HeapArray of a linear element is linear, so each path of its holder
// consumes it, and its destructor is no silent drop of the elements.
struct[[= ::foundation::linear::linear{}]] LinearToken final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    LinearToken() noexcept = default;
    LinearToken(LinearToken&&) noexcept = default;
    LinearToken& operator=(LinearToken&&) noexcept { return *this; }
    LinearToken(LinearToken const&) = delete;
};
static_assert(::foundation::linear::is_linear_v<HeapArray<LinearToken>>);

// A FixedArray of a linear element is linear too, as each owner of the base
// that holds its elements in its own bytes is.
static_assert(::foundation::linear::is_linear_v<FixedArray<LinearToken, 2>>);

static_assert(ViewsTemporary<HeapArray<int>&> && !ViewsTemporary<HeapArray<int>>);
static_assert(!ViewsTemporary<HeapArray<int> const>);

// mint_heap_array_with builds each element in place from the result of
// init, which is exactly a T, so an element that does not copy or move
// passes.  An init that gives a type that converts to T, or that can throw,
// does not pass.
struct Anchored final {
    std::uint64_t position = 0;
    explicit Anchored(std::uint64_t from) noexcept : position{from} {}
    Anchored(Anchored const&) = delete;
    Anchored(Anchored&&) = delete;
};
struct BuildsAnchored final {
    Anchored operator()(std::size_t position) const noexcept { return Anchored{position}; }
};
struct BuildsLong final {
    long operator()(std::size_t position) const noexcept { return static_cast<long>(position); }
};
struct BuildsThrowing final {
    int operator()(std::size_t position) const { return static_cast<int>(position); }
};
static_assert(CanMintHeapArrayWith<Anchored, alignof(Anchored), Alloc, BuildsAnchored>);
static_assert(CanMintHeapArrayWith<Anchored, 64, Alloc, BuildsAnchored>);
static_assert(CanMintHeapArrayWith<long, alignof(long), Alloc, BuildsLong>);
static_assert(!CanMintHeapArrayWith<int, alignof(int), Alloc, BuildsLong>);
static_assert(!CanMintHeapArrayWith<int, alignof(int), Alloc, BuildsThrowing>);
static_assert(!CanMintHeapArrayWith<Anchored, alignof(Anchored), OtherTag, BuildsAnchored>);
static_assert(!CanMintHeapArrayWith<Anchored, 4, Alloc, BuildsAnchored>);

// mint_heap_array_zeroed takes an element of which each bit pattern is a
// value, whose lifetime starts over its bytes: an integer, a float and a
// record of them.  A bool, an enumeration with an enumerator, a pointer and a
// proof do not pass, because zero bytes can be no value of them.
enum class Mode : std::uint8_t {
    first = 1,
    second = 2
};
static_assert(CanMintHeapArrayZeroed<std::uint64_t, 64, Alloc>
              && CanMintHeapArrayZeroed<double, alignof(double), Alloc>);
static_assert(CanMintHeapArrayZeroed<Record, alignof(Record), Alloc>);
static_assert(!CanMintHeapArrayZeroed<bool, alignof(bool), Alloc>);
static_assert(!CanMintHeapArrayZeroed<Mode, alignof(Mode), Alloc>);
static_assert(!CanMintHeapArrayZeroed<int*, alignof(int*), Alloc>);
static_assert(!CanMintHeapArrayZeroed<::foundation::lifetime::detail::HoldsProof,
                                      alignof(::foundation::lifetime::detail::HoldsProof), Alloc>);
static_assert(!CanMintHeapArrayZeroed<std::uint64_t, 64, OtherTag>);

// mint_heap_array_written takes an implicit-lifetime element that a move of
// bytes writes, and a writer that takes a WriteLease with no throw.  A proof
// does not pass.  The lease has no read: no view(), no get(), no subscript
// and no data().  It does not copy or move, so it stays in the frame of the
// mint.
struct WritesNothing final {
    void operator()(WriteLease<int>& lease) const noexcept { static_cast<void>(lease.remaining()); }
};
struct WritesThrowing final {
    void operator()(WriteLease<int>& lease) const { static_cast<void>(lease.remaining()); }
};
static_assert(CanMintHeapArrayWritten<int, alignof(int), Alloc, WritesNothing>);
static_assert(CanMintHeapArrayWritten<int, 64, Alloc, WritesNothing>);
static_assert(!CanMintHeapArrayWritten<int, alignof(int), Alloc, WritesThrowing>);
static_assert(!CanMintHeapArrayWritten<int, alignof(int), OtherTag, WritesNothing>);
static_assert(!CanMintHeapArrayWritten<::foundation::lifetime::detail::HoldsProof,
                                       alignof(::foundation::lifetime::detail::HoldsProof), Alloc, WritesNothing>);
static_assert(!CanMintHeapArrayWritten<Anchored, alignof(Anchored), Alloc, WritesNothing>);
// The lease is a local of the mint, so the mint refuses a writer that can store
// a borrow outside the call, such as a writer with a reference to an Option of
// a View, and admits the same writer with a reference to a count
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h).
template <class Kept>
struct WritesAndKeeps final {
    Kept& kept;
    void operator()(WriteLease<int>& lease) const noexcept { static_cast<void>(lease.remaining()); }
};
static_assert(!CanMintHeapArrayWritten<int, alignof(int), Alloc, WritesAndKeeps<Option<View<int const>>>>);
static_assert(CanMintHeapArrayWritten<int, alignof(int), Alloc, WritesAndKeeps<int>>);
template <class Lease>
concept ReadsLease = requires(Lease& lease) { lease.view(); } || requires(Lease& lease) { lease.get(0); }
                  || requires(Lease& lease) { lease[0]; } || requires(Lease& lease) { lease.data(); };
static_assert(!ReadsLease<WriteLease<int>> && !ReadsLease<WriteLease<Record>>);
static_assert(!std::is_copy_constructible_v<WriteLease<int>> && !std::is_move_constructible_v<WriteLease<int>>);
static_assert(!std::is_copy_assignable_v<WriteLease<int>> && !std::is_move_assignable_v<WriteLease<int>>);
static_assert(sizeof(WriteLease<int>) == 3 * sizeof(std::size_t));

// A count that refuses a start over bytes, the shape of a provenance tag.
// Only its own constructor builds it, so the mints that copy a value or
// build in place take it, and the two mints whose elements start with
// the bytes of the allocation do not.
struct[[= ::foundation::lifetime::no_start_over_bytes{}]] MarkedCount final {
    std::uint64_t count = 0;
};
struct BuildsMarkedCount final {
    MarkedCount operator()(std::size_t) const noexcept { return MarkedCount{}; }
};
struct WritesMarkedCount final {
    void operator()(WriteLease<MarkedCount>& lease) const noexcept { static_cast<void>(lease.remaining()); }
};
static_assert(CanMintHeapArray<MarkedCount, alignof(MarkedCount), Alloc>);
static_assert(CanMintHeapArrayWith<MarkedCount, alignof(MarkedCount), Alloc, BuildsMarkedCount>);
static_assert(!CanMintHeapArrayZeroed<MarkedCount, alignof(MarkedCount), Alloc>);
static_assert(!CanMintHeapArrayWritten<MarkedCount, alignof(MarkedCount), Alloc, WritesMarkedCount>);

// An element is an object type: no reference.
template <class T>
concept HasHeapArray = requires { typename HeapArray<T>; };
static_assert(HasHeapArray<int> && !HasHeapArray<int&> && !HasHeapArray<int const>);

// The empty array holds no storage, in a constant evaluation too.
[[nodiscard]] consteval std::size_t empty_reads() noexcept {
    HeapArray<int> const empty{};
    std::size_t turns = 0;
    for (int const element : empty) {
        turns += static_cast<std::size_t>(element) + 1;
    }
    return empty.size() + turns + (empty.get(0).is_none() ? 0 : 1);
}
static_assert(empty_reads() == 0);

// The four mints that take a count take a HeapCount: zero to the most objects
// of a layout of the element at the alignment, one word, and an Option of it
// is one word.  The bound is the bound of the element: 2^37 - 1 words of
// eight bytes, whose last fact takes 7 bytes of the largest layout, and 2^40
// bytes.  Zero is a count.  A run-time number takes expect_fits or check,
// and an unsigned type whose largest value is at most the bound takes
// of_width with no test: a 32-bit count of words, and no 32-bit count of
// elements of 512 bytes, whose bound is 2^31.
template <class Count, class Unsigned>
concept TakesWidth = requires(Unsigned raw) { Count::of_width(raw); };
struct HeapHalfKibibyte final {
    FixedArray<std::uint8_t, 512> bytes{};
};
static_assert(sizeof(HeapCount<std::uint64_t>) == sizeof(std::size_t)
              && sizeof(Option<HeapCount<std::uint64_t>>) == sizeof(std::size_t));
static_assert(HeapCount<std::uint64_t>::kMostElements == (std::size_t{1} << 37) - 1);
static_assert(HeapCount<std::byte>::kMostElements == std::size_t{1} << 40);
static_assert(HeapCount<HeapHalfKibibyte>::kMostElements == std::size_t{1} << 31);
static_assert(HeapCount<std::uint64_t>::constant<0>().raw() == 0);
static_assert(HeapCount<std::uint64_t>::constant<(std::size_t{1} << 37) - 1>().raw() == (std::size_t{1} << 37) - 1);
static_assert(HeapCount<std::uint64_t>::check(0).is_some()
              && HeapCount<std::uint64_t>::check((std::size_t{1} << 37) - 1).is_some());
static_assert(HeapCount<std::uint64_t>::check(std::size_t{1} << 37).is_none());
static_assert(HeapCount<std::uint64_t>::of_width(std::uint32_t{7}).raw() == 7);
static_assert(HeapCount<std::uint64_t>::expect_fits((std::size_t{1} << 37) - 1, "a count of a layout").raw()
              == (std::size_t{1} << 37) - 1);
static_assert(TakesWidth<HeapCount<std::uint64_t>, std::uint32_t>
              && TakesWidth<HeapCount<std::uint64_t>, std::uint16_t>);
static_assert(!TakesWidth<HeapCount<std::uint64_t>, std::uint64_t> && !TakesWidth<HeapCount<std::uint64_t>, bool>);
static_assert(!TakesWidth<HeapCount<HeapHalfKibibyte>, std::uint32_t>);
static_assert(!std::is_default_constructible_v<HeapCount<int>>
              && !std::is_constructible_v<HeapCount<int>, std::size_t>);
static_assert(!std::is_convertible_v<HeapCount<std::uint32_t>, HeapCount<std::uint64_t>>);

// A MaskedArray holds a pointer and a mask, and its count is the mask and one.
// It moves and does not copy.  Its mint builds each element with the default
// constructor, so an element that does not copy passes, and an element with
// no default constructor does not.  No subscript and no data() reach an
// element.
struct PinnedElement final {
    PinnedElement() noexcept = default;
    PinnedElement(PinnedElement const&) = delete;
    PinnedElement(PinnedElement&&) = delete;
};
static_assert(sizeof(MaskedArray<std::uint64_t>) == 2 * sizeof(std::size_t));
static_assert(sizeof(MaskedArray<std::uint8_t, Alloc, 4096>) == 2 * sizeof(std::size_t));
static_assert(std::is_nothrow_move_constructible_v<MaskedArray<int>>
              && std::is_nothrow_move_assignable_v<MaskedArray<int>>);
static_assert(!std::is_copy_constructible_v<MaskedArray<int>> && !std::is_copy_assignable_v<MaskedArray<int>>);
static_assert(!std::is_trivially_copyable_v<MaskedArray<int>>);
// The array owns its elements alone, so it moves between threads as its
// element does, and a pointer element refuses.
static_assert(::foundation::transfer::Sendable<MaskedArray<int>>
              && ::foundation::transfer::Shareable<MaskedArray<int>>);
static_assert(!::foundation::transfer::Sendable<MaskedArray<int*>>);
static_assert(CanMintMaskedArray<int, alignof(int), Alloc>);
static_assert(CanMintMaskedArray<PinnedElement, 64, Alloc>);
static_assert(CanMintMaskedArray<MoveOnlyElement, alignof(MoveOnlyElement), Alloc>);
static_assert(!CanMintMaskedArray<int, alignof(int), OtherTag>);
static_assert(!CanMintMaskedArray<NoDefault, alignof(NoDefault), Alloc>);
static_assert(!CanMintMaskedArray<int, 3, Alloc>);
static_assert(!CanMintMaskedArray<std::uint64_t, 4, Alloc>);

// The mint takes a MaskedCount: a power of two from 1 to 2^31, one word, and
// an Option of it is one word.  The mint admits an element whose layout holds
// 2^31 slots, so each count fits each array that it mints: 512 bytes pass at
// the alignment 1, and 1024 bytes do not.  At the alignment 512, the room of
// the round-up takes the last slot of 512 bytes, and 256 bytes pass at an
// alignment of up to a page.
struct HalfKibibyte final {
    FixedArray<std::uint8_t, 512> bytes{};
};
struct Kibibyte final {
    FixedArray<std::uint8_t, 1024> bytes{};
};
struct alignas(512) AlignedHalfKibibyte final {
    FixedArray<std::uint8_t, 512> bytes{};
};
struct alignas(256) AlignedQuarterKibibyte final {
    FixedArray<std::uint8_t, 256> bytes{};
};
static_assert(!CanMintMaskedArray<AlignedHalfKibibyte, 512, Alloc>);
static_assert(CanMintMaskedArray<AlignedQuarterKibibyte, 256, Alloc>);
static_assert(CanMintMaskedArray<AlignedQuarterKibibyte, 4096, Alloc>);
static_assert(sizeof(MaskedCount) == sizeof(std::size_t) && sizeof(Option<MaskedCount>) == sizeof(std::size_t));
static_assert(MaskedCount::kMostElements == std::size_t{1} << 31);
static_assert(MaskedCount::constant<1>().raw() == 1 && MaskedCount::constant<1>().mask() == 0);
static_assert(MaskedCount::constant<std::size_t{1} << 31>().mask() == (std::size_t{1} << 31) - 1);
static_assert(MaskedCount::check(64).is_some() && MaskedCount::check(0).is_none() && MaskedCount::check(48).is_none());
static_assert(MaskedCount::check((std::size_t{1} << 31) + 1).is_none()
              && MaskedCount::check(std::size_t{1} << 32).is_none());
static_assert(!std::is_default_constructible_v<MaskedCount> && !std::is_constructible_v<MaskedCount, std::size_t>);
static_assert(CanMintMaskedArray<HalfKibibyte, alignof(HalfKibibyte), Alloc>);
static_assert(!CanMintMaskedArray<Kibibyte, alignof(Kibibyte), Alloc>);
static_assert(!HasSubscript<MaskedArray<int>&> && !HasData<MaskedArray<int>&>);
static_assert(!::foundation::linear::is_linear_v<MaskedArray<int>>);
// A MaskedArray of a linear element is linear, so its holder consumes it.
static_assert(::foundation::linear::is_linear_v<MaskedArray<LinearToken>>);

// at_masked and view() give const elements, also of an array that is not
// const, and with_masked lends the element in place.  A view and an element of
// a temporary are refused.
template <class Array>
concept ReadsMaskedTemporary = requires { std::declval<Array>().at_masked(std::uint64_t{0}); };
static_assert(std::is_same_v<decltype(std::declval<MaskedArray<int>&>().at_masked(0)), int const&>);
static_assert(std::is_same_v<decltype(std::declval<MaskedArray<int> const&>().at_masked(0)), int const&>);
static_assert(std::is_same_v<decltype(std::declval<MaskedArray<int>&>().view()), View<int const>>);
static_assert(ViewsTemporary<MaskedArray<int>&> && !ViewsTemporary<MaskedArray<int>>);
static_assert(!ViewsTemporary<MaskedArray<int> const>);
static_assert(ReadsMaskedTemporary<MaskedArray<int>&> && !ReadsMaskedTemporary<MaskedArray<int>>);
static_assert(!ReadsMaskedTemporary<MaskedArray<int> const>);

// ref_masked gives a Ref of an element that two threads can write, from an
// array that is not const and that has a name.  Each call gives a brand of its
// own.
template <class Array>
concept GivesMaskedRef = requires { std::declval<Array>().ref_masked(std::uint64_t{0}); };
static_assert(std::is_same_v<decltype(*std::declval<MaskedArray<Atomic<int>>&>().ref_masked(0)), Atomic<int>&>);
static_assert(!std::is_same_v<decltype(std::declval<MaskedArray<Atomic<int>>&>().ref_masked(0)),
                              decltype(std::declval<MaskedArray<Atomic<int>>&>().ref_masked(0))>);
static_assert(!GivesMaskedRef<MaskedArray<int>&> && !GivesMaskedRef<MaskedArray<Atomic<int>> const&>);
static_assert(!GivesMaskedRef<MaskedArray<Atomic<int>>> && !GivesMaskedRef<MaskedArray<Atomic<int>> const>);

// A MaskedArray has no public default constructor.  Its emptied state is the
// empty value of its Option, so the Option is two words.  An array of a linear
// element is no droppable payload, so its Option takes the owning form, whose
// flag ends the process at the end of a full Option.  Only the reader of the
// niche builds the key of the empty array.
static_assert(!std::is_default_constructible_v<MaskedArray<int>>);
static_assert(!std::is_default_constructible_v<MaskedArray<std::uint8_t, Alloc, 4096>>);
static_assert(detail::option_form_of<MaskedArray<int>> == detail::OptionForm::emptied);
static_assert(sizeof(Option<MaskedArray<std::uint64_t>>) == 2 * sizeof(std::size_t));
static_assert(sizeof(Option<MaskedArray<std::uint8_t, Alloc, 4096>>) == 2 * sizeof(std::size_t));
static_assert(detail::option_form_of<MaskedArray<LinearToken>> == detail::OptionForm::owning);
static_assert(!std::is_default_constructible_v<emptied_key<MaskedArray<int>>>);

// The empty Option of an array holds no storage, in a constant evaluation too.
[[nodiscard]] consteval bool is_empty_masked_option() noexcept {
    Option<MaskedArray<int>> const empty{none};
    return empty.is_none();
}
static_assert(is_empty_masked_option());

}  // namespace detail::array_checks

}  // namespace foundation::core

namespace foundation::lifetime {

namespace detail::array_start_checks {

using ::foundation::core::detail::array_checks::Record;

// The checked start over an address gives the address of the first object,
// and no View.  Its element is const when the storage or T is const.
// Volatile storage is refused, and so is an array element, because a View of
// the objects holds neither.
template <typename Storage, typename T>
concept can_start_as = requires(Storage* storage) {
    { start_as_array<T>(storage, 1) } -> std::same_as<element_for_storage_t<Storage, T>*>;
};
static_assert(can_start_as<unsigned char, Record> && can_start_as<void, Record>);
static_assert(can_start_as<const unsigned char, Record> && can_start_as<unsigned char, const Record>);
static_assert(!can_start_as<volatile unsigned char, Record> && !can_start_as<const volatile void, Record>,
              "volatile storage is refused, and a caller adds volatile to the address of an element");
static_assert(!can_start_as<unsigned char, HoldsProof> && !can_start_as<const void, ProofShape[1]>,
              "the checked start refuses a proof subobject through every storage qualifier");
static_assert(ImplicitLifetimeThroughout<std::uint32_t[4]> && !can_start_as<unsigned char, std::uint32_t[4]>,
              "a View holds no array element, so the start refuses an array type that the concept accepts");
// The bytes can come from outside the program, so each bit pattern of T is a value.  The
// base starts any implicit-lifetime type over bytes that it wrote itself.
enum class Closed : std::uint8_t {
    first,
    second
};
struct HoldsAFlag {
    std::uint32_t count = 0;
    bool is_last = false;
};
template <typename T>
concept can_start_over_own = requires(unsigned char* storage) {
    { detail::start_over_own_bytes_<T>(storage, 1) } -> std::same_as<T*>;
};
static_assert(!can_start_as<unsigned char, bool> && !can_start_as<unsigned char, Closed>
              && !can_start_as<unsigned char, HoldsAFlag> && !can_start_as<unsigned char, int const*>);
static_assert(can_start_as<unsigned char, std::uint64_t> && can_start_as<unsigned char, float>);
static_assert(can_start_over_own<bool> && can_start_over_own<HoldsAFlag> && can_start_over_own<int const*>
              && !can_start_over_own<HoldsProof>);

}  // namespace detail::array_start_checks

}  // namespace foundation::lifetime

// A class outside the base with the friend of a moved owner does not take the
// free frame door, because the door makes a ViewMut of the run that the friend
// gives.  The same class in the base takes it (InsideFrameOwner).
namespace array_frame_owner_checks {

struct OutsideFrameOwner {
    using element_type = int;
    template <class Key, class Lend>
    friend constexpr decltype(auto) lend_frame_run_(Key const& /*key*/, OutsideFrameOwner& /*owner*/,
                                                    Lend&& lend) noexcept {
        return static_cast<Lend&&>(lend)(::foundation::core::View<int>{});
    }
};
static_assert(!::foundation::core::MovedFrameOwner<OutsideFrameOwner>);

}  // namespace array_frame_owner_checks

// The fresh storage of a HeapArray goes to one array: it moves and does not
// copy or assign, and its end gives back storage that no array took.  No
// public member gives its address, and no number or pointer builds one.
namespace fresh_heap_elements_checks {

using Fresh = ::foundation::core::FreshHeapElements<int, 4>;

template <class Token>
concept GivesStorage = requires(Token& token) { token.take_storage(); };

static_assert(std::is_nothrow_move_constructible_v<Fresh> && !std::is_copy_constructible_v<Fresh>);
static_assert(!std::is_copy_assignable_v<Fresh> && !std::is_move_assignable_v<Fresh>);
static_assert(!std::is_trivially_destructible_v<Fresh> && std::is_nothrow_destructible_v<Fresh>);
static_assert(!GivesStorage<Fresh>);
static_assert(!std::is_constructible_v<Fresh, int*, std::size_t> && !std::is_default_constructible_v<Fresh>);
static_assert(!std::is_constructible_v<Fresh, int*, ::foundation::core::HeapCount<int, 4>>);

// The token keeps the HeapCount of its storage beside its pointer, and the
// count takes no byte past its word, so the token stays two words.
static_assert(sizeof(Fresh) == 2 * sizeof(std::size_t));

// The token owns the storage that its pointer names (owns_its_storage), so it
// holds a borrow only through its element type.
static_assert(::foundation::reflect::carries_annotation(^^::foundation::core::FreshHeapElements<int, 4>,
                                                        ^^::foundation::core::owns_its_storage));
static_assert(::foundation::core::HoldsNoBorrow<Fresh>);
static_assert(::foundation::core::HoldsNoBorrow<::foundation::core::FreshHeapElements<std::byte, 1>>);
static_assert(
    !::foundation::core::HoldsNoBorrow<::foundation::core::FreshHeapElements<::foundation::core::View<int const>, 8>>);

}  // namespace fresh_heap_elements_checks
