// The compile-time checks of foundation/core/Keyed.h.

#include <foundation/core/Keyed.h>

#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Frame.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/Annotation.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::keyed_checks {

struct CheckBrand final {};
struct OtherBrand final {};

using Words = Keyed<HeapArray<int>, CheckBrand>;
using Table = Keyed<MaskedArray<int>, CheckBrand>;
using Line = Keyed<FixedArray<int, 4>, CheckBrand>;
using OtherTable = Keyed<MaskedArray<int>, OtherBrand>;

// A holder is the owner that it holds, with no other byte: the key is empty.
static_assert(sizeof(Words) == sizeof(HeapArray<int>) && alignof(Words) == alignof(HeapArray<int>));
static_assert(sizeof(Table) == sizeof(MaskedArray<int>) && alignof(Table) == alignof(MaskedArray<int>));
static_assert(sizeof(Line) == sizeof(FixedArray<int, 4>) && alignof(Line) == alignof(FixedArray<int, 4>));
static_assert(sizeof(Keyed<FixedArray<unsigned char, 3>, CheckBrand>) == 3);
// A holder of a FixedArray of plain elements ends with no code.
static_assert(std::is_trivially_destructible_v<Line>);

// A holder does not copy and does not move, so no second name holds its
// storage.  The holder of the default owner and a holder of an owner are the
// two constructors, and the second one is explicit.
static_assert(!std::is_copy_constructible_v<Words> && !std::is_move_constructible_v<Words>);
static_assert(!std::is_copy_assignable_v<Words> && !std::is_move_assignable_v<Words>);
static_assert(!std::is_copy_constructible_v<Table> && !std::is_move_constructible_v<Table>);
static_assert(!std::is_copy_assignable_v<Table> && !std::is_move_assignable_v<Table>);
static_assert(!std::is_copy_constructible_v<Line> && !std::is_move_constructible_v<Line>);
static_assert(std::is_nothrow_default_constructible_v<Words> && std::is_nothrow_default_constructible_v<Line>);
static_assert(std::is_nothrow_constructible_v<Words, HeapArray<int>&&>);
static_assert(std::is_nothrow_constructible_v<Table, MaskedArray<int>&&>);
static_assert(!std::is_convertible_v<HeapArray<int>&&, Words>
              && !std::is_constructible_v<Words, HeapArray<int> const&>);

// A holder carries the mark of a keyed owner, and it names its owner, its
// element and its brand.
static_assert(::foundation::reflect::carries_annotation(std::meta::dealias(^^Words), ^^loan_key_mark));
static_assert(::foundation::reflect::carries_annotation(std::meta::dealias(^^Line), ^^loan_key_mark));
static_assert(std::is_same_v<Words::owner_type, HeapArray<int>> && std::is_same_v<Words::element_type, int>);
static_assert(std::is_same_v<Table::brand_type, CheckBrand> && std::is_same_v<Line::element_type, int>);

// The owners of a holder.  A FixedArray with a key brand is no owner of a
// holder: the holder holds the one key.
static_assert(KeyedOwner<HeapArray<int>> && KeyedOwner<MaskedArray<int>> && KeyedOwner<FixedArray<int, 4>>);
static_assert(!KeyedOwner<FixedArray<int, 4, CheckBrand>> && !KeyedOwner<int> && !KeyedOwner<Words>);
static_assert(HoldsHeapArray<HeapArray<int>> && !HoldsHeapArray<MaskedArray<int>>);
static_assert(HoldsMaskedArray<MaskedArray<int>> && !HoldsMaskedArray<FixedArray<int, 4>>);
static_assert(HoldsFixedArray<FixedArray<int, 4>> && !HoldsFixedArray<HeapArray<int>>);

// The owner type is the first argument of a holder, and the requires clause of
// a heap array holds the facts of its element and of its alignment.  So a
// holder of a heap array of a const element, or of an alignment that is no
// power of two, names no type.
template <class T, std::size_t Align, class Brand>
concept NamesHeapHolder = requires { typename Keyed<HeapArray<T, Align>, Brand>; };
template <class T, std::size_t Align, class Brand>
concept NamesMaskedHolder = requires { typename Keyed<MaskedArray<T, Align>, Brand>; };
static_assert(NamesHeapHolder<int, alignof(int), CheckBrand> && NamesMaskedHolder<int, alignof(int), CheckBrand>);
static_assert(!NamesHeapHolder<int const, alignof(int), CheckBrand>
              && !NamesMaskedHolder<int const, alignof(int), CheckBrand>);
static_assert(!NamesHeapHolder<int, 3, CheckBrand> && !NamesMaskedHolder<int, 3, CheckBrand>);
static_assert(!NamesHeapHolder<int, 1, CheckBrand> && NamesHeapHolder<int, 64, CheckBrand>);

// The reads give const elements.
static_assert(std::is_same_v<decltype(std::declval<Words&>().view()), View<int const>>);
static_assert(std::is_same_v<decltype(std::declval<Line&>().view()), View<int const, 4>>);
static_assert(std::is_same_v<decltype(std::declval<Table&>().at_masked(3)), int const&>);
static_assert(std::is_same_v<decltype(std::declval<Line&>().at(index<2>())), int const&>);

// Each owner kind has its own reads and its own doors.
template <class Holder>
concept ReadsMasked = requires(Holder const& holder) { holder.at_masked(std::uint64_t{0}); };
template <class Holder>
concept ReadsPosition = requires(Holder const& holder) { holder.get(std::size_t{0}); };
template <class Holder>
concept ReadsIndex = requires(Holder const& holder) { holder.at(index<0>()); };
template <class Holder>
concept WalksElements = requires(Holder const& holder) { holder.begin(); };
static_assert(ReadsMasked<Table> && !ReadsMasked<Words> && !ReadsMasked<Line>);
static_assert(ReadsPosition<Words> && !ReadsPosition<Table> && !ReadsPosition<Line>);
static_assert(ReadsIndex<Line> && !ReadsIndex<Words> && !ReadsIndex<Table>);
static_assert(WalksElements<Words> && !WalksElements<Table> && !WalksElements<Line>);

inline constexpr auto write_word = [](int& word) noexcept { word = 2; };
using WriteWord = decltype(write_word);
inline constexpr auto give_none = [] noexcept {};
using GiveNone = decltype(give_none);
struct WritesRun final {
    template <class Run>
    void operator()(Run /*run*/) const noexcept {}
};

// The doors of a holder take no key.
template <class Holder, class Body>
concept LendsPosition =
    requires(Holder& holder, Body const& body) { holder.with_element(std::size_t{0}, body, give_none); };
template <class Holder, class Body>
concept LendsMasked = requires(Holder& holder, Body const& body) { holder.with_masked(std::uint64_t{0}, body); };
template <class Holder, class Body>
concept LendsIndex = requires(Holder& holder, Body const& body) { holder.with_element(index<0>(), body); };
template <class Holder, class Body>
concept LendsRun = requires(Holder& holder, Body const& body) { holder.with_mut(body); };
static_assert(LendsPosition<Words, WriteWord> && !LendsPosition<Table, WriteWord> && !LendsPosition<Line, WriteWord>);
static_assert(LendsMasked<Table, WriteWord> && !LendsMasked<Words, WriteWord> && !LendsMasked<Line, WriteWord>);
static_assert(LendsIndex<Line, WriteWord> && !LendsIndex<Words, WriteWord> && !LendsIndex<Table, WriteWord>);
static_assert(LendsRun<Line, WritesRun> && !LendsRun<Words, WritesRun> && !LendsRun<Table, WritesRun>);
// A const holder lends nothing that a body writes.
static_assert(!LendsPosition<Words const, WriteWord> && !LendsMasked<Table const, WriteWord>);
static_assert(!LendsIndex<Line const, WriteWord> && !LendsRun<Line const, WritesRun>);
// The control of LendsPosition and LendsMasked: the element door of an array
// lends an element of Atomic cells in place, and a plain element only through
// its holder.
inline constexpr auto write_cell = [](Atomic<int>& cell) noexcept { cell.store_release(2); };
using WriteCell = decltype(write_cell);
static_assert(LendsPosition<HeapArray<Atomic<int>>, WriteCell> && LendsMasked<MaskedArray<Atomic<int>>, WriteCell>);
static_assert(!LendsPosition<HeapArray<int>, WriteWord> && !LendsMasked<MaskedArray<int>, WriteWord>);
// No door takes a key.
template <class Holder, class Key, class Body>
concept LendsMaskedWithKey =
    requires(Holder& holder, Key& key, Body const& body) { holder.with_masked(key, std::uint64_t{0}, body); };
template <class Holder, class Key>
concept FillsWithKey = requires(Holder& holder, Key& key) { holder.fill(key, 2); };
template <class Holder, class Key, class Array>
concept ReplacesWithKey = requires(Holder& holder, Key& key, Array&& fresh) { holder.replace(key, std::move(fresh)); };
template <class Holder, class Key>
concept TakesWithKey = requires(Holder& holder, Key&& key) { holder.take(std::move(key)); };
static_assert(!LendsMaskedWithKey<Table, LoanKey<CheckBrand>, WriteWord>);
static_assert(!FillsWithKey<Table, LoanKey<CheckBrand>> && !TakesWithKey<Table, LoanKey<CheckBrand>>);
static_assert(!ReplacesWithKey<Table, LoanKey<CheckBrand>, MaskedArray<int>>);

// The gate of the key.  A body that reaches the holder reaches its key: the
// holder by a reference, also to const, a pointer to it, a class that holds
// it, and a second holder of the same class.  A holder of a second brand, or
// of a second owner type, is a second class with a key of its own, so a body
// can reach it.  The checks read the types only, and no code builds a body.
template <class Reached>
struct ReachingBody {
    Reached reached;
    void operator()(int& word) const noexcept { word = 1; }
};
struct HoldsTable {
    Table table{};
    int count = 0;
};
static_assert(!LendsMasked<Table, ReachingBody<Table&>> && !LendsMasked<Table, ReachingBody<Table const&>>);
static_assert(!LendsMasked<Table, ReachingBody<Table const*>> && !LendsMasked<Table, ReachingBody<HoldsTable&>>);
static_assert(!LendsMasked<Table, ReachingBody<HoldsTable const*>>);
static_assert(!LendsMasked<Table, ReachingBody<ReachingBody<Table&>>>);
static_assert(LendsMasked<Table, ReachingBody<OtherTable&>> && LendsMasked<Table, ReachingBody<Words&>>);
static_assert(LendsMasked<Table, ReachingBody<int const&>> && LendsMasked<Table, ReachingBody<MaskedArray<int>&>>);
static_assert(!LendsPosition<Words, ReachingBody<Words&>> && LendsPosition<Words, ReachingBody<Table&>>);
static_assert(!LendsIndex<Line, ReachingBody<Line const&>> && LendsIndex<Line, ReachingBody<Table&>>);
// A key of the brand of a holder from another source, such as a root door,
// is no key of the holder: the brand of the key of a holder is a private
// class.  So a body can hold such a key, and it opens nothing with it.
static_assert(LendsMasked<Table, ReachingBody<LoanKey<CheckBrand>&>>);

// The gate of an erased object.  A body that reaches an ErasedAddress or a
// CallRef reaches no key that the gate of the key can read, and each body
// door refuses it.
struct AddressReachingBody {
    ErasedAddress hidden{};
    void operator()(int& word) const noexcept { word = 1; }
};
struct CallReachingBody {
    CallRef<void() noexcept> const& hidden;
    void operator()(int& word) const noexcept { word = 1; }
};
struct CallReachingRunBody {
    CallRef<void() noexcept> const& hidden;
    template <class Run>
    void operator()(Run /*run*/) const noexcept {}
};
// The walk of the key finds no LoanKey in the two bodies, so the gate of an
// erased object is the gate that refuses them.
static_assert(ReachesNoLoanKey<AddressReachingBody, CheckBrand> && ReachesNoLoanKey<CallReachingBody, CheckBrand>);
static_assert(!LendsMasked<Table, AddressReachingBody> && !LendsMasked<Table, CallReachingBody>);
static_assert(!LendsPosition<Words, AddressReachingBody> && !LendsPosition<Words, CallReachingBody>);
static_assert(!LendsIndex<Line, AddressReachingBody> && !LendsIndex<Line, CallReachingBody>);
static_assert(!LendsRun<Line, CallReachingRunBody>);

// fill, replace and take belong to the two heap arrays.  take gives the array
// back.
template <class Holder>
concept Fills = requires(Holder& holder) { holder.fill(2); };
template <class Holder, class Array>
concept Replaces = requires(Holder& holder, Array&& fresh) { holder.replace(std::move(fresh)); };
template <class Holder>
concept Takes = requires(Holder& holder) { holder.take(); };
static_assert(Fills<Words> && Fills<Table> && !Fills<Line>);
static_assert(Replaces<Words, HeapArray<int>> && Replaces<Table, MaskedArray<int>>
              && !Replaces<Line, FixedArray<int, 4>>);
static_assert(Takes<Words> && Takes<Table> && !Takes<Line>);
static_assert(!Fills<Words const> && !Replaces<Words const, HeapArray<int>> && !Takes<Table const>);
static_assert(std::is_same_v<decltype(std::declval<Words&>().take()), HeapArray<int>>);
static_assert(std::is_same_v<decltype(std::declval<Table&>().take()), MaskedArray<int>>);

// A holder has no value door.
template <class Holder>
concept SetsElement = requires(Holder& holder) { holder.set(std::size_t{0}, 2); };
template <class Holder>
concept SetsMasked = requires(Holder& holder) { holder.set_masked(std::uint64_t{0}, 2); };
static_assert(!SetsElement<Words> && !SetsMasked<Table> && !SetsElement<Line>);

// A holder moves between threads as its owner does.
static_assert(::foundation::transfer::Sendable<Words> && ::foundation::transfer::Sendable<Line>);

// The frame door of a holder of a FixedArray writes the run in a constant
// evaluation, and the element door writes one element.
[[nodiscard]] consteval bool writes_through_its_doors() {
    Line line{};
    line.with_mut([](auto run) noexcept {
        int next = 1;
        for (int& element : run) {
            element = next++;
        }
    });
    int const third = line.with_element(index<2>(), [](int& element) noexcept {
        element += 10;
        return element;
    });
    return third == 13 && line.at(index<0>()) == 1 && line.at(index<2>()) == 13 && line.size() == 4;
}
static_assert(writes_through_its_doors());

// A holder of a FixedHeapArray.  The array does not move and has no default
// value, so the holder has neither of the two first constructors.  It builds
// its array in place from the maker of the array.
using HeapLine = Keyed<FixedHeapArray<int, 4>, CheckBrand>;
using Alloc = ::foundation::effects::Alloc;
static_assert(sizeof(HeapLine) == sizeof(FixedHeapArray<int, 4>)
              && alignof(HeapLine) == alignof(FixedHeapArray<int, 4>));
static_assert(!std::is_copy_constructible_v<HeapLine> && !std::is_move_constructible_v<HeapLine>);
static_assert(!std::is_copy_assignable_v<HeapLine> && !std::is_move_assignable_v<HeapLine>);
static_assert(!std::is_default_constructible_v<HeapLine>);
static_assert(!std::is_constructible_v<HeapLine, FixedHeapArray<int, 4>&&>);
static_assert(std::is_nothrow_constructible_v<HeapLine, FixedHeapArrayOwner<int, 4> const&, Alloc, int const&>);
static_assert(!std::is_convertible_v<FixedHeapArrayOwner<int, 4> const&, HeapLine>);
static_assert(!std::is_constructible_v<HeapLine, FixedHeapArrayOwner<int, 4> const&>);
static_assert(
    !std::is_constructible_v<HeapLine, FixedHeapArrayOwner<int, 4> const&, ::foundation::effects::IO, int const&>);
static_assert(::foundation::reflect::carries_annotation(std::meta::dealias(^^HeapLine), ^^loan_key_mark));
static_assert(std::is_same_v<HeapLine::owner_type, FixedHeapArray<int, 4>>
              && std::is_same_v<HeapLine::element_type, int>);

// A maker builds the owner of a holder of each kind in place, and only the
// owner of the holder: a maker of a second owner type builds nothing.
static_assert(std::is_nothrow_constructible_v<Line, FixedArrayOwner<int, 4> const&>);
static_assert(std::is_nothrow_constructible_v<Line, FixedArrayOwner<int, 4> const&, FixedArray<int, 4> const&>);
static_assert(!std::is_constructible_v<Line, FixedArrayOwner<int, 8> const&>);
static_assert(!std::is_constructible_v<Words, FixedArrayOwner<int, 4> const&>);
static_assert(!std::is_constructible_v<HeapLine, FixedHeapArrayOwner<int, 4, 64> const&, Alloc, int const&>);

// The maker of the owner of a holder takes the proof of Unkeyed and gives the
// array with no key.  The same maker gives the keyed array for the proof of a
// key brand.  A callable with state, and a callable that takes no proof of
// Unkeyed, are no such makers.
static_assert(HeldOwnerMake<FixedArrayOwner<int, 4>>
              && HeldOwnerMake<FixedArrayOwner<int, 4>, FixedArray<int, 4> const&>);
static_assert(HeldOwnerMake<FixedHeapArrayOwner<int, 4>, Alloc, int const&>);
static_assert(!HeldOwnerMake<FixedHeapArrayOwner<int, 4>> && !HeldOwnerMake<FixedHeapArrayOwner<int, 4>, Alloc>);
static_assert(std::is_same_v<held_owner_t<FixedArrayOwner<int, 4>>, FixedArray<int, 4>>);
static_assert(
    std::is_same_v<held_owner_t<FixedHeapArrayOwner<int, 4, 64>, Alloc, int const&>, FixedHeapArray<int, 4, 64>>);
static_assert(std::is_same_v<std::invoke_result_t<FixedArrayOwner<int, 4> const&, MintedBrand<CheckBrand>>,
                             FixedArray<int, 4, CheckBrand>>);
static_assert(
    std::is_same_v<std::invoke_result_t<FixedHeapArrayOwner<int, 4> const&, MintedBrand<CheckBrand>, Alloc, int const&>,
                   FixedHeapArray<int, 4, alignof(int), CheckBrand>>);
struct PlainOwnerMaker final {
    [[nodiscard]] constexpr FixedArray<int, 4> operator()() const noexcept { return FixedArray<int, 4>{}; }
};
struct KeyedOnlyMaker final {
    template <IsKeyBrand Brand>
    [[nodiscard]] constexpr FixedArray<int, 4, Brand> operator()(MintedBrand<Brand> /*proof*/) const noexcept {
        return FixedArray<int, 4, Brand>{};
    }
};
struct MakerWithState final {
    int first = 0;
    [[nodiscard]] constexpr FixedArray<int, 4> operator()(MintedBrand<Unkeyed> /*proof*/) const noexcept {
        return FixedArray<int, 4>{};
    }
};
struct NoOwnerMaker final {
    [[nodiscard]] constexpr int operator()(MintedBrand<Unkeyed> /*proof*/) const noexcept { return 0; }
};
static_assert(!HeldOwnerMake<PlainOwnerMaker> && !HeldOwnerMake<KeyedOnlyMaker> && !HeldOwnerMake<MakerWithState>);
static_assert(!HeldOwnerMake<NoOwnerMaker> && !std::is_constructible_v<Line, PlainOwnerMaker const&>);

// The kinds.  A FixedHeapArray with a key brand is no owner of a holder.  The
// two arrays with a count in their type are one kind for the doors.
static_assert(KeyedOwner<FixedHeapArray<int, 4>> && KeyedOwner<FixedHeapArray<int, 4, 64>>);
static_assert(!KeyedOwner<FixedHeapArray<int, 4, alignof(int), CheckBrand>>);
static_assert(HoldsFixedHeapArray<FixedHeapArray<int, 4>> && !HoldsFixedHeapArray<FixedArray<int, 4>>);
static_assert(!HoldsFixedArray<FixedHeapArray<int, 4>> && !HoldsHeapArray<FixedHeapArray<int, 4>>);
static_assert(HoldsFixedRun<FixedArray<int, 4>> && HoldsFixedRun<FixedHeapArray<int, 4>>);
static_assert(!HoldsFixedRun<HeapArray<int>> && !HoldsFixedRun<MaskedArray<int>> && !HoldsFixedRun<int>);

// The reads and the doors of a holder of a FixedHeapArray are the reads and
// the doors of a holder of a FixedArray, with the same gates.
static_assert(std::is_same_v<decltype(std::declval<HeapLine&>().view()), View<int const, 4>>);
static_assert(std::is_same_v<decltype(std::declval<HeapLine&>().at(index<2>())), int const&>);
static_assert(ReadsIndex<HeapLine> && !ReadsMasked<HeapLine> && !ReadsPosition<HeapLine> && !WalksElements<HeapLine>);
static_assert(LendsIndex<HeapLine, WriteWord> && LendsRun<HeapLine, WritesRun>);
static_assert(!LendsPosition<HeapLine, WriteWord> && !LendsMasked<HeapLine, WriteWord>);
static_assert(!LendsIndex<HeapLine const, WriteWord> && !LendsRun<HeapLine const, WritesRun>);
static_assert(!LendsIndex<HeapLine, ReachingBody<HeapLine const&>> && !LendsIndex<HeapLine, ReachingBody<HeapLine*>>);
static_assert(LendsIndex<HeapLine, ReachingBody<Line&>> && LendsIndex<Line, ReachingBody<HeapLine&>>);
static_assert(!LendsIndex<HeapLine, AddressReachingBody> && !LendsIndex<HeapLine, CallReachingBody>);
static_assert(!LendsRun<HeapLine, CallReachingRunBody>);
static_assert(!Fills<HeapLine> && !Takes<HeapLine> && !Replaces<HeapLine, FixedHeapArray<int, 4>>);
template <class Holder>
concept SetsIndex = requires(Holder& holder) { holder.set(index<0>(), 2); };
static_assert(SetsIndex<FixedHeapArray<int, 4>> && !SetsIndex<HeapLine> && !SetsIndex<Line>);
static_assert(::foundation::transfer::Sendable<HeapLine>);

// The mint of a local holder takes a maker of the owner of a holder and its
// arguments, with no throw.  A caller names no brand.
template <class Make, class... Arguments>
concept MintsHolder =
    requires(Make const& make, Arguments&&... arguments) { mint_keyed(make, static_cast<Arguments&&>(arguments)...); };
template <class Brand>
concept MintsNamedBrand = requires { mint_keyed<Brand>(fixed_array_owner<int, 4>); };
static_assert(MintsHolder<FixedArrayOwner<int, 4>> && MintsHolder<FixedArrayOwner<int, 4>, FixedArray<int, 4> const&>);
static_assert(MintsHolder<FixedHeapArrayOwner<int, 4>, Alloc, int const&>);
static_assert(!MintsHolder<FixedHeapArrayOwner<int, 4>> && !MintsHolder<PlainOwnerMaker>);
static_assert(!MintsHolder<KeyedOnlyMaker> && !MintsHolder<MakerWithState> && !MintsHolder<NoOwnerMaker>);
static_assert(!MintsNamedBrand<CheckBrand> && !MintsNamedBrand<Unkeyed>);
static_assert(noexcept(mint_keyed(fixed_array_owner<int, 4>)));

// Two mint calls give two classes of a holder of one owner type.  A minted
// holder is a holder: it is the owner with no other byte, it does not move,
// and its doors have the gate of the key.  A body of a door of one class can
// reach a holder of the second class, and no holder of its own class.  The
// fresh brand of a mint does not leave the body of its call, so the aliases
// stand in the body.  A minted holder writes its elements through its doors in
// a constant evaluation.
[[nodiscard]] consteval bool mints_and_writes() {
    auto first = mint_keyed(fixed_array_owner<int, 4>);
    auto second = mint_keyed(fixed_array_owner<int, 4>);
    using Minted = decltype(first);
    using MintedAgain = decltype(second);
    using MintedHeap = decltype(mint_keyed(fixed_heap_array_owner<int, 4, 64>, std::declval<Alloc>(), 0));
    static_assert(!std::is_same_v<Minted, MintedAgain>);
    static_assert(std::is_same_v<typename Minted::owner_type, FixedArray<int, 4>>
                  && sizeof(Minted) == sizeof(FixedArray<int, 4>));
    static_assert(std::is_same_v<typename MintedHeap::owner_type, FixedHeapArray<int, 4, 64>>);
    static_assert(!std::is_copy_constructible_v<Minted> && !std::is_move_constructible_v<Minted>);
    static_assert(!std::is_same_v<typename Minted::brand_type, typename MintedAgain::brand_type>
                  && IsKeyBrand<typename Minted::brand_type>);
    static_assert(LendsRun<Minted, WritesRun> && LendsIndex<Minted, WriteWord> && LendsIndex<MintedHeap, WriteWord>);
    static_assert(!LendsIndex<Minted, ReachingBody<Minted&>> && !LendsIndex<Minted, ReachingBody<Minted const*>>);
    static_assert(LendsIndex<Minted, ReachingBody<MintedAgain&>> && LendsIndex<MintedAgain, ReachingBody<Minted&>>);
    static_assert(LendsIndex<Minted, ReachingBody<Line&>> && LendsIndex<Line, ReachingBody<Minted&>>);
    static_cast<void>(first.size() + second.size());

    auto holder = mint_keyed(fixed_array_owner<int, 3>, FixedArray<int, 3>{1, 2, 3});
    holder.with_mut([](auto run) noexcept {
        for (int& element : run) {
            element *= 2;
        }
    });
    int const last = holder.with_element(index<2>(), [](int& element) noexcept {
        element += 1;
        return element;
    });
    return last == 7 && holder.at(index<0>()) == 2 && holder.at(index<1>()) == 4 && holder.size() == 3;
}
static_assert(mints_and_writes());

}  // namespace detail::keyed_checks

}  // namespace foundation::core
