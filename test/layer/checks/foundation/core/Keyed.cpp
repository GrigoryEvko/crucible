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

// The owners of a holder.  A holder is no owner of a holder: the holder holds
// the one key.
static_assert(KeyedOwner<HeapArray<int>> && KeyedOwner<MaskedArray<int>> && KeyedOwner<FixedArray<int, 4>>);
static_assert(!KeyedOwner<int> && !KeyedOwner<Words>);
static_assert(HoldsHeapArray<HeapArray<int>> && !HoldsHeapArray<MaskedArray<int>>);
static_assert(HoldsMaskedArray<MaskedArray<int>> && !HoldsMaskedArray<FixedArray<int, 4>>);
static_assert(HoldsFixedArray<FixedArray<int, 4>> && !HoldsFixedArray<HeapArray<int>>);

// The kind reads the owner type itself: a cv-qualified owner and a reference
// to an owner are no owner, and an alias reads as the type that it names.
// The count and the index type of a fixed run come from the same functions.
using LineOwner = FixedArray<int, 4>;
static_assert(!KeyedOwner<HeapArray<int> const> && !KeyedOwner<FixedArray<int, 4>&> && KeyedOwner<LineOwner>);
static_assert(!HoldsFixedRun<FixedArray<int, 4> const> && HoldsFixedRun<LineOwner>);
static_assert(keyed_owner_extent_of_(^^LineOwner) == 4 && keyed_owner_extent_of_(^^HeapArray<int>) == dynamic_extent);
static_assert(std::is_same_v<typename[:keyed_owner_index_of_(^^FixedHeapArray<int, 8>):], Index<8>>);
static_assert(std::is_same_v<typename[:keyed_owner_index_of_(^^MaskedArray<int>):], NoKeyedIndex>);

// The owner type is the first argument of a holder, and the requires clause of
// a heap array holds the facts of its element and of its alignment.  So a
// holder of a heap array of a const element, or of an alignment that is no
// power of two, names no type.
template <class T, std::size_t Align, class Brand>
concept NamesHeapHolder = requires { typename Keyed<HeapArray<T, Alloc, Align>, Brand>; };
template <class T, std::size_t Align, class Brand>
concept NamesMaskedHolder = requires { typename Keyed<MaskedArray<T, Alloc, Align>, Brand>; };
static_assert(NamesHeapHolder<int, alignof(int), CheckBrand> && NamesMaskedHolder<int, alignof(int), CheckBrand>);
static_assert(!NamesHeapHolder<int const, alignof(int), CheckBrand>
              && !NamesMaskedHolder<int const, alignof(int), CheckBrand>);
static_assert(!NamesHeapHolder<int, 3, CheckBrand> && !NamesMaskedHolder<int, 3, CheckBrand>);
static_assert(!NamesHeapHolder<int, 1, CheckBrand> && NamesHeapHolder<int, 64, CheckBrand>);

// No holder gives a borrow of its storage out of a call: no view(), get(),
// at(), at_masked() and no cursor of a range loop, for each kind.
template <class Holder>
concept GivesBorrowOfStorage =
    requires(Holder const& holder) { holder.view(); } || requires(Holder const& holder) { holder.get(std::size_t{0}); }
    || requires(Holder const& holder) { holder.at(index<0>()); }
    || requires(Holder const& holder) { holder.at_masked(std::uint64_t{0}); }
    || requires(Holder const& holder) { holder.begin(); };
static_assert(!GivesBorrowOfStorage<Words> && !GivesBorrowOfStorage<Table> && !GivesBorrowOfStorage<Line>);
// The control: the owners of the holders give these reads.
static_assert(GivesBorrowOfStorage<HeapArray<int>> && GivesBorrowOfStorage<MaskedArray<int>>
              && GivesBorrowOfStorage<FixedArray<int, 4>>);

// The value reads give a copy, and no borrow.  A position read gives an
// Option of the copy, a read at a proven index or at a masked key gives the
// copy.
static_assert(std::is_same_v<decltype(std::declval<Words const&>().read(std::size_t{0})), Option<int>>);
static_assert(std::is_same_v<decltype(std::declval<Line const&>().read(std::size_t{0})), Option<int>>);
static_assert(std::is_same_v<decltype(std::declval<Line const&>().read(index<2>())), int>);
static_assert(std::is_same_v<decltype(std::declval<Table const&>().read_masked(3)), int>);
template <class Holder>
concept CopiesPosition = requires(Holder const& holder) { holder.read(std::size_t{0}); };
template <class Holder>
concept CopiesIndex = requires(Holder const& holder) { holder.read(index<0>()); };
template <class Holder>
concept CopiesMasked = requires(Holder const& holder) { holder.read_masked(std::uint64_t{0}); };
static_assert(CopiesPosition<Words> && CopiesPosition<Line> && !CopiesPosition<Table>);
static_assert(CopiesIndex<Line> && !CopiesIndex<Words> && !CopiesIndex<Table>);
static_assert(CopiesMasked<Table> && !CopiesMasked<Words> && !CopiesMasked<Line>);

// An element that copies by its bytes and holds a borrow of other storage has
// the value reads: the copy holds that borrow and no borrow of the holder.  An
// element with an end of its own does not copy by its bytes, so it has no
// value read and no value write.
struct EndsItself {
    int value = 0;
    constexpr ~EndsItself() {}
};
using Views = Keyed<HeapArray<View<int const>>, CheckBrand>;
using Ending = Keyed<HeapArray<EndsItself>, CheckBrand>;
using EndingLine = Keyed<FixedArray<EndsItself, 4>, CheckBrand>;
static_assert(!HoldsNoBorrow<View<int const>> && PlainPayload<View<int const>> && !PlainPayload<EndsItself>);
static_assert(CopiesPosition<Views>);
static_assert(std::is_same_v<decltype(std::declval<Views const&>().read(std::size_t{0})), Option<View<int const>>>);
static_assert(!CopiesPosition<Ending> && !CopiesPosition<EndingLine> && !CopiesIndex<EndingLine>);

// An element that does not move, such as a class that holds an Atomic, has a
// holder of each kind.  No declaration of a holder names a type that needs a
// moved element, such as an Option of the element, so each holder of such an
// element is a class.  It has no value read, and its doors lend the element in
// place.
struct HoldsCell {
    Atomic<int> cell{};
};
using Cells = Keyed<HeapArray<HoldsCell>, CheckBrand>;
using CellLine = Keyed<FixedArray<HoldsCell, 4>, CheckBrand>;
using CellRing = Keyed<FixedHeapArray<HoldsCell, 4>, CheckBrand>;
using CellTable = Keyed<MaskedArray<HoldsCell>, CheckBrand>;
static_assert(!std::is_nothrow_move_constructible_v<HoldsCell> && !PlainPayload<HoldsCell>);
static_assert(sizeof(Cells) == sizeof(HeapArray<HoldsCell>) && sizeof(CellLine) == sizeof(FixedArray<HoldsCell, 4>));
static_assert(sizeof(CellRing) == sizeof(FixedHeapArray<HoldsCell, 4>));
static_assert(sizeof(CellTable) == sizeof(MaskedArray<HoldsCell>) && !CopiesMasked<CellTable>);
static_assert(!CopiesPosition<Cells> && !CopiesPosition<CellLine> && !CopiesPosition<CellRing>);
static_assert(!CopiesIndex<CellLine> && !CopiesIndex<CellRing>);

// The value writes put a value at a place of a holder that is not const.
template <class Holder>
concept WritesPosition = requires(Holder& holder) { holder.write(std::size_t{0}, 2); };
template <class Holder>
concept WritesIndex = requires(Holder& holder) { holder.write(index<0>(), 2); };
template <class Holder>
concept WritesMasked = requires(Holder& holder) { holder.write_masked(std::uint64_t{0}, 2); };
static_assert(WritesPosition<Words> && !WritesPosition<Table> && !WritesPosition<Line>);
static_assert(WritesIndex<Line> && !WritesIndex<Words> && !WritesIndex<Table>);
static_assert(WritesMasked<Table> && !WritesMasked<Words> && !WritesMasked<Line>);
static_assert(!WritesPosition<Words const> && !WritesIndex<Line const> && !WritesMasked<Table const>);
template <class Holder, class Element>
concept WritesElement = requires(Holder& holder, Element element) { holder.write(std::size_t{0}, element); };
static_assert(WritesElement<Views, View<int const>> && !WritesElement<Ending, EndsItself>);

// The proven indices of a holder of a FixedArray, as the array gives them.
static_assert(std::is_same_v<decltype(Line::indices()), IndexRange<4>>);
template <class Holder>
concept GivesIndices = requires { Holder::indices(); };
static_assert(GivesIndices<Line> && !GivesIndices<Words> && !GivesIndices<Table>);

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
// A const holder of a MaskedArray lends an element for a read, also one that
// does not copy, and not to a body that reaches the holder.
inline constexpr auto read_word = [](int const& word) noexcept { return word; };
inline constexpr auto read_slot = [](HoldsCell const& slot) noexcept { return slot.cell.load_acquire(); };
struct ReadsWithTable final {
    Table const& reached;
    void operator()(int const& /*word*/) const noexcept {}
};
static_assert(LendsMasked<Table const, decltype(read_word)> && LendsMasked<CellTable const, decltype(read_slot)>);
static_assert(!LendsMasked<Table const, ReadsWithTable> && !LendsMasked<Words const, decltype(read_word)>);
// The control of LendsPosition and LendsMasked: the element door of an array
// lends an element of Atomic cells in place, and a plain element only through
// its holder.
inline constexpr auto write_cell = [](Atomic<int>& cell) noexcept { cell.store_release(2); };
using WriteCell = decltype(write_cell);
static_assert(LendsPosition<HeapArray<Atomic<int>>, WriteCell> && LendsMasked<MaskedArray<Atomic<int>>, WriteCell>);
static_assert(!LendsPosition<HeapArray<int>, WriteWord> && !LendsMasked<MaskedArray<int>, WriteWord>);
// The doors of a holder of an element that does not move lend the element and
// the run in place.
inline constexpr auto write_slot = [](HoldsCell& slot) noexcept { slot.cell.store_release(2); };
using WriteSlot = decltype(write_slot);
static_assert(LendsPosition<Cells, WriteSlot> && LendsIndex<CellLine, WriteSlot> && LendsIndex<CellRing, WriteSlot>);
static_assert(LendsRun<CellLine, WritesRun> && LendsRun<CellRing, WritesRun>);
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
    Reached reached{};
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
// A key of the named brand of a holder is no key of the holder: the brand of
// the key of a holder is a private class.  So a body can hold such a key, and
// it opens nothing with it.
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
struct AddressReachingRunBody {
    ErasedAddress hidden{};
    template <class Run>
    void operator()(Run /*run*/) const noexcept {}
};
// The walk of the key finds no LoanKey in the bodies.  The store gate refuses a
// CallRef too (foundation/core/CaptureStore.h), but it admits an ErasedAddress.
// So the gate of an erased object alone refuses each body with an address.
static_assert(StoresNoBorrowOutside<AddressReachingBody> && StoresNoBorrowOutside<AddressReachingRunBody>);
static_assert(ReachesNoLoanKey<AddressReachingBody, CheckBrand> && ReachesNoLoanKey<CallReachingBody, CheckBrand>);
static_assert(!LendsMasked<Table, AddressReachingBody> && !LendsMasked<Table, CallReachingBody>);
static_assert(!LendsPosition<Words, AddressReachingBody> && !LendsPosition<Words, CallReachingBody>);
static_assert(!LendsIndex<Line, AddressReachingBody> && !LendsIndex<Line, CallReachingBody>);
static_assert(!LendsRun<Line, AddressReachingRunBody> && !LendsRun<Line, CallReachingRunBody>);

// The read door of each kind lends the View of the const elements to a body,
// also of a const holder.  A body that gives the View back, stores it outside
// the door, reaches the holder or reaches an erased object does not compile,
// so no View of the storage leaves the door.
template <class Holder, class Body>
concept LendsView = requires(Holder const& holder, Body const& body) { holder.with_view(body); };
struct CountsRun final {
    template <class Run>
    [[nodiscard]] std::size_t operator()(Run run) const noexcept {
        return run.size();
    }
};
struct GivesRun final {
    template <class Run>
    [[nodiscard]] Run operator()(Run run) const noexcept {
        return run;
    }
};
struct StoresRun {
    View<int const>& kept;
    template <class Run>
    void operator()(Run run) const noexcept {
        kept = run;
    }
};
template <class Reached>
struct ReachingRunBody {
    Reached reached{};
    template <class Run>
    void operator()(Run /*run*/) const noexcept {}
};
static_assert(LendsView<Words, CountsRun> && LendsView<Table, CountsRun> && LendsView<Line, CountsRun>);
static_assert(!LendsView<Words, GivesRun> && !LendsView<Line, GivesRun> && !LendsView<Table, GivesRun>);
static_assert(!LendsView<Words, StoresRun> && !LendsView<Table, StoresRun>);
static_assert(!LendsView<Words, ReachingRunBody<Words const&>> && !LendsView<Line, ReachingRunBody<Line const*>>);
static_assert(LendsView<Words, ReachingRunBody<Table const&>> && LendsView<Line, ReachingRunBody<Words&>>);
static_assert(!LendsView<Words, AddressReachingRunBody> && !LendsView<Line, AddressReachingRunBody>);
static_assert(!LendsView<Words, CallReachingRunBody> && !LendsView<Line, CallReachingRunBody>);
// A body that writes its View into a holder of Views of a second class stores
// a borrow outside the door, so the store gate refuses it.  A body that only
// reads the second holder passes.
struct WritesRunInto {
    Views& views;
    template <class Run>
    void operator()(Run run) const noexcept {
        views.write(0, run);
    }
};
struct ReadsViewsCount {
    Views const& views;
    template <class Run>
    [[nodiscard]] std::size_t operator()(Run run) const noexcept {
        return run.size() + views.size();
    }
};
static_assert(!LendsView<Words, WritesRunInto> && LendsView<Words, ReadsViewsCount>);
static_assert(std::is_same_v<std::invoke_result_t<CountsRun const&, View<int const, 4>>, std::size_t>);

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

// A holder has no set, no exchange and no update: its value write is write.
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
    return third == 13 && line.read(index<0>()) == 1 && line.read(index<2>()) == 13 && line.size() == 4;
}
static_assert(writes_through_its_doors());

// The value doors and the read door of a holder of a FixedArray work in a
// constant evaluation.
[[nodiscard]] consteval bool copies_through_its_value_doors() {
    Line line{};
    line.write(index<1>(), 5);
    line.write(index<3>(), 7);
    int const sum = line.with_view([](auto run) noexcept {
        int total = 0;
        for (int const element : run) {
            total += element;
        }
        return total;
    });
    bool const has_last = line.read(std::size_t{3}).is_some_and([](int element) noexcept { return element == 7; });
    return line.read(index<1>()) == 5 && has_last && line.read(std::size_t{4}).is_none() && sum == 12;
}
static_assert(copies_through_its_value_doors());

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
// array, and it takes no proof of a key brand.  A callable with state, and a
// callable that takes no proof of Unkeyed, are no such makers.
static_assert(HeldOwnerMake<FixedArrayOwner<int, 4>>
              && HeldOwnerMake<FixedArrayOwner<int, 4>, FixedArray<int, 4> const&>);
static_assert(HeldOwnerMake<FixedHeapArrayOwner<int, 4>, Alloc, int const&>);
static_assert(!HeldOwnerMake<FixedHeapArrayOwner<int, 4>> && !HeldOwnerMake<FixedHeapArrayOwner<int, 4>, Alloc>);
static_assert(std::is_same_v<held_owner_t<FixedArrayOwner<int, 4>>, FixedArray<int, 4>>);
static_assert(
    std::is_same_v<held_owner_t<FixedHeapArrayOwner<int, 4, 64>, Alloc, int const&>, FixedHeapArray<int, 4, 64>>);
static_assert(!std::is_invocable_v<FixedArrayOwner<int, 4> const&, MintedBrand<CheckBrand>>);
static_assert(!std::is_invocable_v<FixedHeapArrayOwner<int, 4> const&, MintedBrand<CheckBrand>, Alloc, int const&>);
struct PlainOwnerMaker final {
    [[nodiscard]] constexpr FixedArray<int, 4> operator()() const noexcept { return FixedArray<int, 4>{}; }
};
struct KeyedOnlyMaker final {
    template <IsKeyBrand Brand>
    [[nodiscard]] constexpr FixedArray<int, 4> operator()(MintedBrand<Brand> /*proof*/) const noexcept {
        return FixedArray<int, 4>{};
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

// The kinds.  The two arrays with a count in their type are one kind for the
// doors.
static_assert(KeyedOwner<FixedHeapArray<int, 4>> && KeyedOwner<FixedHeapArray<int, 4, 64>>);
static_assert(HoldsFixedHeapArray<FixedHeapArray<int, 4>> && !HoldsFixedHeapArray<FixedArray<int, 4>>);
static_assert(!HoldsFixedArray<FixedHeapArray<int, 4>> && !HoldsHeapArray<FixedHeapArray<int, 4>>);
static_assert(HoldsFixedRun<FixedArray<int, 4>> && HoldsFixedRun<FixedHeapArray<int, 4>>);
static_assert(!HoldsFixedRun<HeapArray<int>> && !HoldsFixedRun<MaskedArray<int>> && !HoldsFixedRun<int>);

// The reads and the doors of a holder of a FixedHeapArray are the reads and
// the doors of a holder of a FixedArray, with the same gates.
static_assert(std::is_same_v<decltype(std::declval<HeapLine const&>().read(index<2>())), int>);
static_assert(CopiesIndex<HeapLine> && CopiesPosition<HeapLine> && !CopiesMasked<HeapLine>);
static_assert(!GivesBorrowOfStorage<HeapLine> && GivesBorrowOfStorage<FixedHeapArray<int, 4>>);
static_assert(LendsView<HeapLine, CountsRun> && !LendsView<HeapLine, GivesRun>);
static_assert(LendsIndex<HeapLine, WriteWord> && LendsRun<HeapLine, WritesRun>);
static_assert(!LendsPosition<HeapLine, WriteWord> && !LendsMasked<HeapLine, WriteWord>);
static_assert(!LendsIndex<HeapLine const, WriteWord> && !LendsRun<HeapLine const, WritesRun>);
static_assert(!LendsIndex<HeapLine, ReachingBody<HeapLine const&>> && !LendsIndex<HeapLine, ReachingBody<HeapLine*>>);
static_assert(LendsIndex<HeapLine, ReachingBody<Line&>> && LendsIndex<Line, ReachingBody<HeapLine&>>);
static_assert(!LendsIndex<HeapLine, AddressReachingBody> && !LendsIndex<HeapLine, CallReachingBody>);
static_assert(!LendsRun<HeapLine, AddressReachingRunBody> && !LendsRun<HeapLine, CallReachingRunBody>);
static_assert(!Fills<HeapLine> && !Takes<HeapLine> && !Replaces<HeapLine, FixedHeapArray<int, 4>>);
template <class Holder>
concept SetsIndex = requires(Holder& holder) { holder.set(index<0>(), 2); };
static_assert(SetsIndex<FixedHeapArray<int, 4>> && !SetsIndex<HeapLine> && !SetsIndex<Line>);
static_assert(::foundation::transfer::Sendable<HeapLine>);

// The mint of a local holder takes a maker of the owner of a holder and its
// arguments, with no throw.  Its one gate is HeldOwnerMake, which the
// statements above hold.  The fixtures of the mint hold a brand that a caller
// names and each maker that the gate refuses.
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
    return last == 7 && holder.read(index<0>()) == 2 && holder.read(index<1>()) == 4 && holder.size() == 3;
}
static_assert(mints_and_writes());

// The frame door of a holder gives the result of its body: void for a body
// that gives void, and the value of a body that gives a value.  No key comes
// back, because no door of a holder takes a key.
static_assert(std::is_same_v<decltype(std::declval<Line&>().with_mut(WritesRun{})), void>);
static_assert(std::is_same_v<decltype(std::declval<Line&>().with_mut(CountsRun{})), std::size_t>);
static_assert(std::is_same_v<decltype(std::declval<HeapLine&>().with_mut(CountsRun{})), std::size_t>);

// A value read of a minted holder gives the element below the count and no
// value at the count, and a frame writes through the RefMut of get_mut, in a
// constant evaluation too.
[[nodiscard]] consteval int reads_below_the_count() {
    auto holder = mint_keyed(fixed_array_owner<int, 3>, FixedArray<int, 3>{5, 6, 7});
    int total = holder.read(std::size_t{2}).expect("2 is below 3");
    holder.with_mut([](auto run) noexcept {
        auto element = run.get_mut(0).expect("0 is below 3");
        *element = 1;
    });
    total += holder.read(index<0>());
    return holder.read(std::size_t{3}).is_none() ? total : -1;
}
static_assert(reads_below_the_count() == 8);

}  // namespace detail::keyed_checks

}  // namespace foundation::core
