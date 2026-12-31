// The compile-time checks of foundation/core/LendTable.h: the lend table of
// the owners of the layer foundation.
//
// Each row states what the owner gives to the scope of its caller, the named
// doors of it that end, move or free below a borrow, the storage mark that
// its class states, its step of the ladder, and how it stands against the
// lend rule.  A row with a pin has one instance in the roster of this file.
// In the column mark, owns is owns_its_storage and keeps is keeps_its_blocks.
// An assert holds the four common read verbs and the mark of each instance,
// and each other verb or door that the pin of its row names.  The other
// cells, and the step and the rule of each row, come from a read of the
// header of the owner.
//
//   owner             gives out                doors that end, move or free    mark         step            rule
//   FixedArray        view, cursor, at, get    none (writes are in place)      none         flow_kind       agrees
//   HeapArray         view, cursor, get        none                            none         flow_kind       agrees
//   MaskedArray       view, at_masked          none                            none         flow_kind       agrees
//   FixedHeapArray    view, cursor, at         none                            none         flow_kind       agrees
//   HeapText          view, cursor             none                            none         flow_kind       agrees
//   FixedText         view, cursor             none (clear and append write    none         flow_kind       agrees
//                                              in place)
//   Keyed, heap       nothing: with_view, read replace, take                   none         capture_gate    agrees
//   Keyed, masked     nothing: with_view,      replace, take                   none         capture_gate    agrees
//                     read_masked
//   Keyed, fixed      nothing: with_view, read none (writes are in place)      none         capture_gate    agrees
//   Keyed, fixed heap nothing: with_view, read none (writes are in place)      none         capture_gate    agrees
//   FixedList         view, cursor, get        append, insert, set, exchange,  none         flow_kind       open
//                                              remove, take_last, clear, drain
//   SlotMap           get(key)                 insert, remove                  none         flow_kind       open
//   AlignedBytes      view                     reset                           none         flow_kind       open
//   AnyAlignedBytes   view                     none                            none         flow_kind       agrees
//   SmallList         nothing: with_view       append, take_last, clear        none         run_time_guard  agrees
//   GrowText          nothing: with_view       append, clear, freeze           none         run_time_guard  agrees
//   Seat              nothing: step, take      step                            none         run_time_guard  agrees
//   SegmentList       get, last, walk,         none (drain takes an rvalue)    keeps, owns  storage_stays   agrees
//                     segments, cursor
//   LiveList          prefix                   none                            owns         storage_stays   agrees
//   BumpArena         Ref and ArenaRun of make none                            owns         storage_stays   agrees
//   EpochArena        nothing: with_epoch      the end of an epoch             owns         capture_gate    agrees
//   EpochBacking      nothing                  none (the mint of an arena      owns         no_borrow       agrees
//                                              takes an rvalue)
//   UniqueValue       nothing: value() copies  none                            none         no_borrow       agrees
//   HeapBitSet        nothing: with_keys       none (each change writes in     none         flow_kind       agrees
//                                              place)
//   Box               *box, box->              none (consume takes an rvalue)  none         flow_kind       agrees
//   Hole              nothing                  none (consume takes an rvalue)  none         no_borrow       agrees
//   BoxWord           nothing: borrow(key,     none (claim_box takes an        none         flow_kind       agrees
//                     body)                    rvalue)
//   CacheLine         *line, line->            none                            none         flow_kind       agrees
//   SwissTableBuffer  ctrl, slots              reset                           none         flow_kind       open
//   Option, plain or  cursor, as_ref(option)   none (take, fill and replace    none         flow_kind       agrees
//   niche                                      write in place)
//   Option, owning    nothing: match, with_mut take, fill, replace             none         run_time_guard  agrees
//   Option, emptied   nothing: match, with_mut take, fill, replace             none         capture_gate    agrees
//                     of the frame part
//   Result, plain     nothing: match           none (a consumer takes an       none         flow_kind       agrees
//                                              rvalue)
//   Result, owning    nothing: match           none (a consumer takes an       none         run_time_guard  agrees
//                                              rvalue)
//   OneOf             get<T>()                 none (with_mut writes in place) none         flow_kind       agrees
//   ArenaFrame        nothing: the FrameRef    none                            none         scope_brand     agrees
//                     of make, in a body
//   WindowStack       nothing: the ViewMut of  none (no move, no assignment)   none         scope_brand     agrees
//                     a window, in an arm
//   ArenaParcel       view<I>()                none                            none         flow_kind       agrees
//   UnwrittenBytes    nothing: write           none (fill and write take an    none         key_or_frame    agrees
//                                              rvalue)
//   KeyedBytes        nothing: with_view and   none (no move, no assignment)   none         capture_gate    agrees
//                     the window doors
//   ChunkSource       the views of the records none (no move, no assignment)   owns         storage_stays   agrees
//                     that start_chunk
//                     builds
//   ResidentSpan      bytes(): the View of     none (a move takes the map,     owns         storage_stays   agrees
//                     its map                  whose pages keep their address)
//   NodeSpan          view                     none (the end and the moves     none         flow_kind       agrees
//                                              give the span back)
//   UnwrittenSpan     nothing                  none (zeroed takes an rvalue)   none         no_borrow       agrees
//   GuardedRegion     data_mut                 none (keep_until_exit takes an  none         flow_kind       agrees
//                                              rvalue)
//   SharedArena       nothing: make gives an   none                            none         no_borrow       agrees
//                     ArenaKept
//   ArenaKept         ref                      none                            none         flow_kind       agrees
//   KeptSlot          observe                  none (the end of its arena      owns         storage_stays   agrees
//                                              releases the share)
//   KeptWord          observe                  none (replace keeps the old     owns         storage_stays   agrees
//                                              share in a list)
//   ReplacedShares    nothing                  none                            owns         no_borrow       agrees
//
// Classes that own no storage
//   A Link, a FrameLink and a BrandedView hold a borrow and own nothing.  A
//   Link and a FrameLink give the Ref that they hold and a cursor of it.  A
//   BrandedView gives its View and a cursor.  A borrow from one of them is a
//   borrow of its store, so the row of the store holds the step.  This file
//   pins their read verbs, and that they state no mark and free nothing.
//
// Rows in other check files
//   An owner of the layer fixy has its row as a pin in the check file of its
//   own header, because this file names only the layer foundation.  Each such
//   pin runs holds_row of LendTable.h on its row.
//
// The four rows Keyed are the holder template of foundation/core/Keyed.h with
// a HeapArray, a MaskedArray, a FixedArray and a FixedHeapArray as its owner.
//
// Rows that open work changes
//   The read doors of Option, Result and OneOf change in work that is open.
//   A series that changes one of them changes its pin in this file.
//
// Open rows
//   AlignedBytes gives a borrow out beside a door that frees the storage, and
//   a holder Keyed, which has such doors, lends only in a body.  A SwissTableBuffer
//   does the same: ctrl() and slots() give a View beside reset(), which gives
//   the allocation back.  A FixedList gives a borrow out beside doors that end
//   an element in storage that stays, and a SlotMap gives one beside remove,
//   which ends an element.  The Ref of get is the one borrow that a SlotMap
//   gives out: its walks are body doors whose gate refuses a body that
//   reaches the map (foundation/core/SlotMap.h).
//   The row of a FixedList has a limit: its storage stays, but an element can
//   own heap storage.  The end of such an element frees that storage, so a
//   borrow that reaches it through the element then names freed memory.
//   The row of a SlotMap has a limit too: its pin is a map of int.  A map of
//   an element whose move runs code also holds a count of its lends, for the
//   doors that run that code (SlotMapLends).
//
// Rows that lend in a body or give a reference of their own
//   A HeapBitSet lends the walk of its ids to the body of with_keys.  The door
//   states borrow_match, so the kind borrow-match refuses a body that changes
//   the set, and no door of the set frees its words.  A Box gives a reference
//   and a pointer to its object from an lvalue.  No named door of a Box ends
//   the object below them: consume and release_to_word take an rvalue, which
//   the kind stale-borrow reads as a move.  A Hole holds storage with no
//   object, and no door of it gives a borrow.  A CacheLine gives a reference
//   and a pointer to its cell from an lvalue, as a Box does, and no door of
//   it ends the cell.  A WindowStack lends each window only to the open arm
//   of a window door, as a ViewMut with the scope brand of the call.  Its
//   foreign doors read no capture of an arm, and each call of one stands in
//   an opt-out region of the class ABI (foundation/core/WindowStack.h).
//
// How the roster stays complete
//   Each owner on OwnerCore has its state in the namespace detail::owner.
//   count_states_with_no_row() walks that namespace and counts each state
//   that no owner of the roster covers.  count_marked_classes_with_no_row()
//   walks a namespace and counts each class that states a storage mark and is
//   not in the roster.  This file walks the namespaces foundation::core and
//   foundation::alloc with it.  The walk units compile this file
//   after each header of the base, so the two walks read each header.
//   Reflection reads no mark and no member of a class template.  So an owner
//   that is a class template with no state on OwnerCore, such as FixedArray,
//   FixedList, LiveList and the arenas, is in the roster by hand.

#include <foundation/core/LendTable.h>

#include <foundation/AlignedBytes.h>
#include <foundation/Brand.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/SwissTableBuffer.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/alloc/SpanCache.h>
#include <foundation/alloc/Spans.h>
#include <foundation/alloc/Window.h>
#include <foundation/core/ArenaFrame.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Branded.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Grow.h>
#include <foundation/core/KeptWord.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Link.h>
#include <foundation/core/List.h>
#include <foundation/core/LiveList.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Seat.h>
#include <foundation/core/SegmentList.h>
#include <foundation/core/SharedArena.h>
#include <foundation/core/SlotMap.h>
#include <foundation/core/SmallList.h>
#include <foundation/core/Text.h>
#include <foundation/core/UniqueValue.h>
#include <foundation/core/WindowStack.h>
#include <foundation/os/GuardedRegion.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/ReflectionList.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::core::detail::lend_table_checks {

// True when the class carries the mark of a keyed owner.
template <class Owner>
inline constexpr bool is_keyed_owner = states_mark<Owner, ^^loan_key_mark>;

// The tags and the brands of the instances.
struct RowBrand final {};
struct MapTag final {};
struct MapBrand final {};
struct BitTag final {};
struct AppendRole final {};
class LogWriter;
struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};
struct[[= ::foundation::brand::arena_member_brand{}]] Member final {
    static consteval ByteCount epoch_budget() noexcept { return ByteCount{4096}; }
};

using Words = FixedArray<int, 4>;
using Heap = HeapArray<int>;
using Masked = MaskedArray<int>;
using FixedHeap = FixedHeapArray<int, 4>;
using Frozen = HeapText;
using Characters = FixedText<8>;
using KeyedWords = Keyed<HeapArray<int>, RowBrand>;
using KeyedTable = Keyed<MaskedArray<int>, RowBrand>;
using KeyedLine = Keyed<FixedArray<int, 4>, RowBrand>;
using KeyedHeapLine = Keyed<FixedHeapArray<int, 4>, RowBrand>;
using List = FixedList<int, 4>;
using Map = SlotMap<int, MapTag, MapBrand, std::uint32_t>;
using Bytes = ::foundation::AlignedBytes<64>;
using AnyBytes = ::foundation::AnyAlignedBytes<64>;
using Small = SmallList<int, 4>;
using Grown = GrowText;
using Seated = Seat<int>;
using Segments = SegmentList<int>;
using Live = LiveList<int, ::foundation::SoleWriterProof<LogWriter, AppendRole>>;
using Arena = BumpArena<Family>;
using Epochs = ::foundation::alloc::EpochArena<Member>;
using Backing = ::foundation::alloc::EpochBacking<Member>;
using Unique = UniqueValue<int>;
using Bits = HeapBitSet<BitTag>;
using Boxed = Box<int>;
using Holed = Hole<8, 8>;
using Line = CacheLine<int>;
using Table = ::foundation::SwissTableBuffer<void*>;

// The instances of the sums, the arena frame and the keyed owners.
struct FrameScope final {};
enum class Fault : std::uint8_t {
    broken
};
// A word that only moves.  An Option of it takes the owning form.
struct MovedWord final {
    std::uint64_t value = 0;

    MovedWord() noexcept = default;
    MovedWord(MovedWord&&) noexcept = default;
    MovedWord& operator=(MovedWord&&) noexcept = default;
    MovedWord(MovedWord const&) = delete("a moved word only moves, so an Option of it takes the owning form");
    MovedWord& operator=(MovedWord const&) = delete("a moved word only moves");
};
using PlainOption = Option<int>;
using NicheOption = Option<Ref<int, Family>>;
using OwningOption = Option<MovedWord>;
using EmptiedOption = Option<Boxed>;
using PlainResult = Result<int, Fault>;
using OwningResult = Result<Boxed, Fault>;
using Sum = OneOf<int, long>;
using Frame = ArenaFrame<Family, FrameScope>;
using Windows = WindowStack<int, 4>;
using Parcel = ArenaParcel<Family, int>;
using Unwritten = ::foundation::UnwrittenBytes<64>;
using KeyedBlock = ::foundation::KeyedBytes<RowBrand, 64>;
using Chunks = ::foundation::alloc::ChunkSource;
using Span = ::foundation::alloc::ResidentSpan;
using NodeSpanOwner = ::foundation::alloc::NodeSpan;
using UnwrittenSpanOwner = ::foundation::alloc::UnwrittenSpan;
using Region = ::foundation::os::GuardedRegion;
using Shared = SharedArena<Family>;
using Kept = ArenaKept<int const, Family>;
using KeptPlace = KeptSlot<int const, Family>;
class KeptTable final {};
using KeptCellWord = KeptWord<int const, Family, KeptTable>;

// The instances of the classes that own no storage.
using Arrow = Link<int, Family>;
using FrameArrow = FrameLink<int, Family>;
using Branded = BrandedView<int, FrameScope>;

// The arrays give a View, a cursor and an element out of a call, and no named
// door of them frees the storage.  Each pin states the four common verbs in
// the two directions, so a new read verb of an owner turns this file red.
static_assert(GivesView<Words> && GivesCursor<Words> && GivesElement<Words> && !GivesMaskedElement<Words>);
static_assert(requires(Words const& words) { words.at(index<0>()); });
static_assert(holds_row<Words>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

static_assert(GivesView<Heap> && GivesCursor<Heap> && GivesElement<Heap> && !GivesMaskedElement<Heap>);
static_assert(holds_row<Heap>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

static_assert(GivesView<Masked> && !GivesCursor<Masked> && !GivesElement<Masked> && GivesMaskedElement<Masked>);
static_assert(holds_row<Masked>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

static_assert(GivesView<FixedHeap> && GivesCursor<FixedHeap> && !GivesElement<FixedHeap>
              && !GivesMaskedElement<FixedHeap>);
static_assert(requires(FixedHeap const& array) { array.at(index<0>()); });
static_assert(holds_row<FixedHeap>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

static_assert(GivesView<Frozen> && GivesCursor<Frozen> && !GivesElement<Frozen> && !GivesMaskedElement<Frozen>);
static_assert(holds_row<Frozen>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// A FixedText gives the View and the cursors of its characters out of a
// call.  clear and append write the count and the characters in place, and
// the buffer is a part of the object, so no door of it frees storage.
static_assert(GivesView<Characters> && GivesCursor<Characters> && !GivesElement<Characters>
              && !GivesMaskedElement<Characters>);
static_assert(requires(Characters& text) {
    text.clear();
    text.append('a');
});
static_assert(holds_row<Characters>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// A holder Keyed lends in a body.  It gives no borrow of its storage out of a
// call: a value read gives a copy, and the read door with_view lends the View
// to a body.  The gate of each door refuses a body that reaches the holder,
// and the kind loan-key-static of the plugin holds the static route (the
// step capture_gate).  So replace and take of the two heap kinds end no
// storage below a borrow, and each row agrees.  A holder carries the mark of
// a keyed owner.
static_assert(!GivesBorrowOut<KeyedWords> && !GivesBorrowOut<KeyedTable> && !GivesBorrowOut<KeyedLine>
              && !GivesBorrowOut<KeyedHeapLine>);
static_assert(requires(KeyedLine const& line) { line.read(index<0>()); });
static_assert(requires(KeyedHeapLine const& line) { line.read(index<0>()); });
static_assert(requires(KeyedWords const& words) { words.read(std::size_t{0}); });
static_assert(requires(KeyedTable const& table) { table.read_masked(std::uint64_t{0}); });
static_assert(is_keyed_owner<KeyedWords> && is_keyed_owner<KeyedTable> && is_keyed_owner<KeyedLine>
              && !is_keyed_owner<Heap> && !is_keyed_owner<Words> && !is_keyed_owner<FixedHeap>);
static_assert(is_keyed_owner<KeyedHeapLine> && !std::is_move_constructible_v<KeyedHeapLine>
              && !std::is_move_assignable_v<KeyedHeapLine>);
static_assert(holds_row<KeyedWords>(LendClass::lends_in_body, StorageMark::bare, LendStep::capture_gate,
                                    LendRule::agrees));
static_assert(holds_row<KeyedTable>(LendClass::lends_in_body, StorageMark::bare, LendStep::capture_gate,
                                    LendRule::agrees));
static_assert(holds_row<KeyedLine>(LendClass::lends_in_body, StorageMark::bare, LendStep::capture_gate,
                                   LendRule::agrees));
static_assert(holds_row<KeyedHeapLine>(LendClass::lends_in_body, StorageMark::bare, LendStep::capture_gate,
                                       LendRule::agrees));

// A FixedList gives its read verbs beside the doors that end an element.
static_assert(GivesView<List> && GivesCursor<List> && GivesElement<List> && !GivesMaskedElement<List>);
static_assert(requires(List& list) {
    list.take_last();
    list.clear();
});
static_assert(holds_row<List>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::open));

// A SlotMap gives the element of a key beside remove, and it walks its values
// and its keys only in a body.
static_assert(!GivesView<Map> && !GivesCursor<Map> && !GivesElement<Map> && !GivesMaskedElement<Map>);
static_assert(requires(Map const& map, SlotKey<MapTag, MapBrand> key) {
    map.get(key);
    map.for_each_key([](SlotKey<MapTag, MapBrand>) noexcept {});
    map.for_each_value([](int const&) noexcept {});
});
static_assert(requires(Map& map, SlotKey<MapTag, MapBrand> key) { map.remove(key); });
static_assert(holds_row<Map>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::open));

// An AlignedBytes gives a View of its block beside reset(), which gives the
// block back.
static_assert(GivesView<Bytes> && !GivesCursor<Bytes> && !GivesElement<Bytes> && !GivesMaskedElement<Bytes>);
template <class Owner>
concept GivesBlockBack = requires(Owner& owner) { owner.reset(); };
static_assert(GivesBlockBack<Bytes>);
static_assert(holds_row<Bytes>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::open));

// An AnyAlignedBytes gives a View of its block too, and no named door of it gives
// the block back: its end and its moves do.
static_assert(GivesView<AnyBytes> && !GivesCursor<AnyBytes> && !GivesElement<AnyBytes>
              && !GivesMaskedElement<AnyBytes>);
static_assert(!GivesBlockBack<AnyBytes>);
static_assert(holds_row<AnyBytes>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// The owners that lend only in a body, with a count or a flag at run time.
template <class Owner>
concept LendsViewToBody = requires(Owner const& owner) { owner.with_view([](auto const&) noexcept {}); };
static_assert(!GivesBorrowOut<Small> && LendsViewToBody<Small>);
static_assert(holds_row<Small>(LendClass::lends_in_body, StorageMark::bare, LendStep::run_time_guard,
                               LendRule::agrees));
static_assert(!GivesBorrowOut<Grown> && LendsViewToBody<Grown> && !LendsViewToBody<Words>);
static_assert(holds_row<Grown>(LendClass::lends_in_body, StorageMark::bare, LendStep::run_time_guard,
                               LendRule::agrees));
static_assert(!GivesBorrowOut<Seated>);
static_assert(holds_row<Seated>(LendClass::lends_in_body, StorageMark::bare, LendStep::run_time_guard,
                                LendRule::agrees));

// The owners whose storage stays: no named door moves or ends an element, and
// the class states it.
static_assert(!GivesView<Segments> && GivesCursor<Segments> && GivesElement<Segments> && !GivesMaskedElement<Segments>);
static_assert(requires(Segments const& list) {
    list.last();
    list.walk();
    list.segments();
});
static_assert(holds_row<Segments>(LendClass::gives_out, StorageMark::keeps_and_owns, LendStep::storage_stays,
                                  LendRule::agrees));

static_assert(!GivesBorrowOut<Live>);
static_assert(requires(Live const& list) { list.prefix(); });
static_assert(holds_row<Live>(LendClass::gives_out, StorageMark::owns_its_storage, LendStep::storage_stays,
                              LendRule::agrees));

static_assert(!GivesBorrowOut<Arena>);
static_assert(holds_row<Arena>(LendClass::gives_out, StorageMark::owns_its_storage, LendStep::storage_stays,
                               LendRule::agrees));

// An EpochArena ends the objects of an epoch, and only the body of that epoch
// names them.
static_assert(!GivesBorrowOut<Epochs>);
static_assert(holds_row<Epochs>(LendClass::lends_in_body, StorageMark::owns_its_storage, LendStep::capture_gate,
                                LendRule::agrees));

// An EpochBacking gives no borrow of the memory that it holds, so no step applies.
static_assert(!GivesBorrowOut<Backing>);
static_assert(holds_row<Backing>(LendClass::gives_nothing, StorageMark::owns_its_storage, LendStep::no_borrow,
                                 LendRule::agrees));

// A UniqueValue gives a copy of its value and no borrow, so no step applies.
static_assert(!GivesBorrowOut<Unique>);
static_assert(std::is_same_v<decltype(std::declval<Unique const&>().value()), int>);
static_assert(holds_row<Unique>(LendClass::gives_nothing, StorageMark::bare, LendStep::no_borrow, LendRule::agrees));
static_assert(!holds_row<Words>(LendClass::gives_out, StorageMark::bare, LendStep::no_borrow, LendRule::agrees));
static_assert(!holds_row<Unique>(LendClass::gives_nothing, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// A HeapBitSet lends the walk of its ids to a body, and it gives no cursor
// out.  Its changes write the words in place.
template <class Owner>
concept LendsKeysToBody = requires(Owner const& owner) { owner.with_keys([](auto const&) noexcept {}); };
static_assert(!GivesBorrowOut<Bits> && LendsKeysToBody<Bits>);
static_assert(requires(Bits& bits, BitId<BitTag> id) {
    bits.set(id);
    bits.reset(id);
    bits.clear();
});
static_assert(holds_row<Bits>(LendClass::lends_in_body, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// A Box gives a reference and a pointer to its object from an lvalue, and
// none of the four common verbs.  consume takes an rvalue, so no named door
// of an lvalue ends the object.
template <class Owner>
concept GivesObjectOut = requires(Owner& owner) {
    *owner;
    owner.operator->();
};
template <class Owner>
concept ConsumesAnLvalue = requires(Owner& owner) { owner.consume(); };
template <class Owner>
concept ConsumesAnRvalue = requires(Owner&& owner) { static_cast<Owner&&>(owner).consume(); };
static_assert(!GivesBorrowOut<Boxed> && GivesObjectOut<Boxed>);
static_assert(std::is_same_v<decltype(*std::declval<Boxed&>()), int&>);
static_assert(ConsumesAnRvalue<Boxed> && !ConsumesAnLvalue<Boxed>);
static_assert(holds_row<Boxed>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// A CacheLine gives a reference and a pointer to its cell from an lvalue, as
// a Box does, and none of the four common verbs.  It always holds its cell,
// and no door of it ends the cell or frees storage.
static_assert(!GivesBorrowOut<Line> && GivesObjectOut<Line>);
static_assert(std::is_same_v<decltype(*std::declval<Line&>()), int&>);
static_assert(holds_row<Line>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// A Hole gives no borrow, and consume takes an rvalue.
static_assert(!GivesBorrowOut<Holed> && !GivesObjectOut<Holed>);
static_assert(ConsumesAnRvalue<Holed> && !ConsumesAnLvalue<Holed>);
static_assert(holds_row<Holed>(LendClass::gives_nothing, StorageMark::bare, LendStep::no_borrow, LendRule::agrees));

// A BoxWord lends its object only to the body of borrow, for a member of its
// authority, and the borrow with no body is deleted.  claim_box takes the
// word as an rvalue, so no named door of an lvalue word ends the object.  The
// borrow states borrow_match, so the kind borrow-match refuses a body that
// claims the word, which it captures by reference, while the object is lent.
struct WordAuthority final {};
using Worded = BoxWord<int, WordAuthority>;
static_assert(!GivesBorrowOut<Worded> && !GivesObjectOut<Worded>);
static_assert(holds_row<Worded>(LendClass::lends_in_body, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// A SwissTableBuffer gives the Views of ctrl() and slots() beside reset(),
// which gives the allocation back: an open row.
static_assert(!GivesBorrowOut<Table>);
static_assert(requires(Table const& table) {
    table.ctrl();
    table.slots();
});
static_assert(requires(Table& table) { table.reset(); });
static_assert(holds_row<Table>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::open));

// An Option has four forms.  A plain Option and a niche Option own nothing:
// they give a cursor out, and they count no lend.  An owning Option gives no
// cursor: it lends its payload to an arm and counts the lend.  An emptied
// Option, such as an Option of a Box, holds its owner alone and counts no
// lend.  It gives no cursor, and it lends the frame part of its owner, the
// object of the Box, to an arm.  The arm gate refuses an arm that reaches a
// writer of the Option, and the kind loan-key-static of the plugin holds the
// static route (the step capture_gate).  The free function as_ref(option) of
// foundation/core/Ref.h is a cell from a read: a concept of this file on it
// would read an open template.
static_assert(detail::option_form_of<int> == detail::OptionForm::plain);
static_assert(detail::option_form_of<Ref<int, Family>> == detail::OptionForm::niche);
static_assert(detail::option_form_of<MovedWord> == detail::OptionForm::owning);
static_assert(detail::option_form_of<Boxed> == detail::OptionForm::emptied);
static_assert(!GivesBorrowOut<EmptiedOption>);
static_assert(requires(EmptiedOption& option) { option.take(); });
static_assert(holds_row<EmptiedOption>(LendClass::lends_in_body, StorageMark::bare, LendStep::capture_gate,
                                       LendRule::agrees));
static_assert(!GivesView<PlainOption> && GivesCursor<PlainOption> && !GivesElement<PlainOption>
              && !GivesMaskedElement<PlainOption>);
static_assert(!GivesView<NicheOption> && GivesCursor<NicheOption> && !GivesElement<NicheOption>
              && !GivesMaskedElement<NicheOption>);
static_assert(holds_row<PlainOption>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));
static_assert(holds_row<NicheOption>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));
static_assert(!GivesBorrowOut<OwningOption>);
static_assert(requires(OwningOption& option) { option.take(); });
static_assert(holds_row<OwningOption>(LendClass::lends_in_body, StorageMark::bare, LendStep::run_time_guard,
                                      LendRule::agrees));

// A Result gives none of the four verbs.  It lends a payload to an arm.  A
// Result of plain payloads counts no lend, and the kind borrow-match holds
// the arm.  A Result with an owning payload counts the lend.
static_assert(!GivesBorrowOut<PlainResult> && !GivesBorrowOut<OwningResult>);
static_assert(holds_row<PlainResult>(LendClass::lends_in_body, StorageMark::bare, LendStep::flow_kind,
                                     LendRule::agrees));
static_assert(holds_row<OwningResult>(LendClass::lends_in_body, StorageMark::bare, LendStep::run_time_guard,
                                      LendRule::agrees));

// A OneOf gives a Ref of its active alternative out through get<T>(), and
// none of the four verbs.  The row has a limit: its pin is a OneOf of plain
// alternatives.  A OneOf with an owning alternative counts the lend of its
// borrow match and of with_mut, and get<T>() counts none.
template <class Owner, class Alternative>
concept GivesAlternative = requires(Owner const& owner) { owner.template get<Alternative>(); };
static_assert(!GivesBorrowOut<Sum> && GivesAlternative<Sum, int> && GivesAlternative<Sum, long>);
static_assert(holds_row<Sum>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// An ArenaFrame lives in the body of a frame door.  Its make gives a FrameRef
// with the scope brand of the frame, which names no object outside the body.
// No caller builds or copies an ArenaFrame.
static_assert(!GivesBorrowOut<Frame>);
static_assert(!std::is_constructible_v<Frame, BumpArena<Family>&> && !std::is_copy_constructible_v<Frame>);
static_assert(holds_row<Frame>(LendClass::lends_in_body, StorageMark::bare, LendStep::scope_brand, LendRule::agrees));

// A WindowStack lends each window only to the open arm of a window door, as a
// ViewMut with the scope brand of the call.  It gives no View of its storage
// and no element, it does not move, and no door of it frees its storage.
template <class Owner>
concept LendsWindowToArm = requires(Owner& owner) {
    owner.with_window(WindowCount{1}, [](auto const&) noexcept { return 0; }, [] noexcept { return 0; });
};
static_assert(!GivesBorrowOut<Windows> && LendsWindowToArm<Windows> && !LendsWindowToArm<Words>);
static_assert(!std::is_move_constructible_v<Windows> && !std::is_move_assignable_v<Windows>);
static_assert(holds_row<Windows>(LendClass::lends_in_body, StorageMark::bare, LendStep::scope_brand, LendRule::agrees));

// An ArenaParcel gives the View of a run out through view<I>(), and no door of
// it other than a move and its end frees the arena.
template <class Owner>
concept GivesRunView = requires(Owner const& owner) { owner.template view<0>(); };
static_assert(!GivesBorrowOut<Parcel> && GivesRunView<Parcel>);
static_assert(holds_row<Parcel>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// An UnwrittenBytes gives no borrow out.  fill and write take the block by
// an rvalue, so the block is in the call while a writer has its bytes.
template <class Owner>
concept FillsAnLvalue = requires(Owner& owner) { owner.fill(std::uint8_t{0}); };
template <class Owner>
concept FillsAnRvalue = requires(Owner&& owner) { static_cast<Owner&&>(owner).fill(std::uint8_t{0}); };
static_assert(!GivesBorrowOut<Unwritten> && FillsAnRvalue<Unwritten> && !FillsAnLvalue<Unwritten>);
static_assert(holds_row<Unwritten>(LendClass::lends_in_body, StorageMark::bare, LendStep::key_or_frame,
                                   LendRule::agrees));

// A KeyedBytes holds its own key and lends its bytes only in a body: with_view
// and the window doors, whose gate refuses a body that reaches the block.  It
// does not move and takes no assignment, and no door of it gives the block
// back.
static_assert(!GivesBorrowOut<KeyedBlock>);
static_assert(is_keyed_owner<KeyedBlock> && !std::is_move_constructible_v<KeyedBlock>
              && !std::is_move_assignable_v<KeyedBlock>);
static_assert(!GivesBlockBack<KeyedBlock>);
static_assert(holds_row<KeyedBlock>(LendClass::lends_in_body, StorageMark::bare, LendStep::capture_gate,
                                    LendRule::agrees));

// A ChunkSource of the namespace foundation::alloc gives the views of its
// record tables, which lend the Ref of a record that a start built.  It does
// not move, and no member of it ends a record or gives a page back, which its
// storage mark states.
template <class Owner>
concept StartsChunkRecord = requires(Owner& owner) {
    owner.chunk_view();
    owner.slab_view();
};
static_assert(!GivesBorrowOut<Chunks> && StartsChunkRecord<Chunks>);
static_assert(!std::is_move_constructible_v<Chunks> && !std::is_move_assignable_v<Chunks>);
static_assert(holds_row<Chunks>(LendClass::gives_out, StorageMark::owns_its_storage, LendStep::storage_stays,
                                LendRule::agrees));

// A ResidentSpan of the namespace foundation::alloc gives the View of the map
// that it owns.  It moves with its reservation, whose pages keep their
// address, and no member of it ends the map before the end of the span, which
// its storage mark states.
template <class Owner>
concept GivesBytes = requires(Owner& owner) { owner.bytes(); };
static_assert(GivesBytes<Span> && std::is_move_constructible_v<Span> && !std::is_copy_constructible_v<Span>);
static_assert(holds_row<Span>(LendClass::gives_out, StorageMark::owns_its_storage, LendStep::storage_stays,
                              LendRule::agrees));

// A NodeSpan of the namespace foundation::alloc gives a View of its span.  No
// named door of it gives the span back: its end and its moves do.
static_assert(GivesView<NodeSpanOwner> && !GivesCursor<NodeSpanOwner> && !GivesElement<NodeSpanOwner>
              && !GivesMaskedElement<NodeSpanOwner>);
static_assert(holds_row<NodeSpanOwner>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// An UnwrittenSpan gives no borrow of its bytes, which hold no value.  Its door zeroed
// takes the span by an rvalue and gives a NodeSpan.
static_assert(!GivesBorrowOut<UnwrittenSpanOwner>);
static_assert(holds_row<UnwrittenSpanOwner>(LendClass::gives_nothing, StorageMark::bare, LendStep::no_borrow,
                                            LendRule::agrees));

// A GuardedRegion gives a pointer to its bytes from an lvalue, and none of the four common
// verbs.  keep_until_exit takes an rvalue, and it unmaps nothing.
template <class Owner>
concept KeepsAnLvalue = requires(Owner& owner) { owner.keep_until_exit(); };
template <class Owner>
concept KeepsAnRvalue = requires(Owner&& owner) { static_cast<Owner&&>(owner).keep_until_exit(); };
static_assert(!GivesBorrowOut<Region> && std::is_same_v<decltype(std::declval<Region&>().data_mut()), char*>);
static_assert(KeepsAnRvalue<Region> && !KeepsAnLvalue<Region>);
static_assert(holds_row<Region>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// A SharedArena gives its objects only as owners of a share.
static_assert(!GivesBorrowOut<Shared>);
static_assert(holds_row<Shared>(LendClass::gives_nothing, StorageMark::bare, LendStep::no_borrow, LendRule::agrees));

// An ArenaKept lends its object from an lvalue, and no named door of it gives the share back: its
// end, its move and its assignment do, and the kind stale-borrow reads the three.
template <class Owner>
concept LendsItsObject = requires(Owner const& owner) { owner.ref(); };
static_assert(!GivesBorrowOut<Kept> && LendsItsObject<Kept>);
static_assert(holds_row<Kept>(LendClass::gives_out, StorageMark::bare, LendStep::flow_kind, LendRule::agrees));

// A slot and a word lend the object that they own a share of.  No code moves one or assigns to it.
// The end of the arena of a slot releases its share, and a replace of a word puts the old share into
// the list of the table.  So no member ends an object below a borrow, which the storage mark states.
template <class Owner>
concept LendsItsWord = requires(Owner const& owner) { owner.observe(); };
static_assert(!GivesBorrowOut<KeptPlace> && LendsItsWord<KeptPlace>);
static_assert(!GivesBorrowOut<KeptCellWord> && LendsItsWord<KeptCellWord>);
static_assert(!std::is_move_constructible_v<KeptPlace> && !std::is_move_constructible_v<KeptCellWord>);
static_assert(holds_row<KeptPlace>(LendClass::gives_out, StorageMark::owns_its_storage, LendStep::storage_stays,
                                   LendRule::agrees));
static_assert(holds_row<KeptCellWord>(LendClass::gives_out, StorageMark::owns_its_storage, LendStep::storage_stays,
                                      LendRule::agrees));
static_assert(!GivesBorrowOut<ReplacedShares> && !std::is_move_constructible_v<ReplacedShares>);
static_assert(holds_row<ReplacedShares>(LendClass::gives_nothing, StorageMark::owns_its_storage, LendStep::no_borrow,
                                        LendRule::agrees));

// The classes that own no storage.  A Link and a FrameLink give the Ref that
// they hold and a cursor of it, and a BrandedView gives the View that it
// holds.  Each states no storage mark, and its end frees nothing.
template <class Holder>
inline constexpr bool owns_no_storage =
    storage_mark_of(std::meta::dealias(^^Holder)) == StorageMark::bare && std::is_trivially_destructible_v<Holder>;
static_assert(!GivesView<Arrow> && GivesCursor<Arrow> && !GivesElement<Arrow> && !GivesMaskedElement<Arrow>);
static_assert(!GivesView<FrameArrow> && GivesCursor<FrameArrow> && !GivesElement<FrameArrow>
              && !GivesMaskedElement<FrameArrow>);
static_assert(GivesView<Branded> && GivesCursor<Branded> && !GivesElement<Branded> && !GivesMaskedElement<Branded>);
static_assert(owns_no_storage<Arrow> && owns_no_storage<FrameArrow> && owns_no_storage<Branded>);
static_assert(!owns_no_storage<Heap> && !owns_no_storage<Segments>);

// The roster: one instance of each owner kind with a pin.
template <class... Owners>
struct LendRoster final {};
using Roster =
    LendRoster<Words, Heap, Masked, FixedHeap, Frozen, Characters, KeyedWords, KeyedTable, KeyedLine, KeyedHeapLine,
               List, Map, Bytes, AnyBytes, Small, Grown, Seated, Segments, Live, Arena, Epochs, Backing, Unique, Bits,
               Boxed, Holed, Line, Table, PlainOption, NicheOption, OwningOption, EmptiedOption, PlainResult,
               OwningResult, Sum, Frame, Windows, Parcel, Unwritten, KeyedBlock, Chunks, Span, NodeSpanOwner,
               UnwrittenSpanOwner, Region, Shared, Kept, KeptPlace, KeptCellWord, ReplacedShares>;

// The count of the owner states of the home namespace that no owner of the
// roster covers.  An owner of the roster with no state on OwnerCore counts as
// stale in the verdict, and this count does not read the stale owners.
template <class... Owners>
[[nodiscard]] consteval std::size_t count_states_with_no_row(LendRoster<Owners...> /*roster*/) {
    OwnerRosterVerdict const verdict = verdict_of_owner_roster<OwnerHomes<owner_state_home>, ^^OwnerCore, Owners...>();
    return verdict.roster - verdict.covered;
}
static_assert(count_states_with_no_row(Roster{}) == 0);

// Stand-in classes for the walk of the marked classes: two with a storage
// mark and one with none.
namespace standin_owners {
struct[[= owns_its_storage{}]] Keeper final {};
struct[[= keeps_its_blocks{}]] Holder final {};
struct Plain final {};
}  // namespace standin_owners

// The count of the classes of a namespace that state a storage mark and are
// not in the roster.  A class template gives no class to this walk, so the
// walk finds only a class that is no template.
// Complexity: O(members * owners).
template <std::meta::info Home, class... Owners>
[[nodiscard]] consteval std::size_t count_marked_classes_with_no_row(LendRoster<Owners...> /*roster*/) {
    std::size_t missing = 0;
    ::foundation::reflect::ReflectionList const members =
        ::foundation::reflect::reflection_list(std::meta::members_of(Home, std::meta::access_context::current()));
    for (std::size_t position = 0; position < members.size(); ++position) {
        std::meta::info const member = members[position];
        bool const is_class =
            std::meta::is_type(member) && !std::meta::is_type_alias(member) && std::meta::is_class_type(member);
        if (!is_class || !std::meta::is_complete_type(member)) {
            continue;
        }
        if (storage_mark_of(member) == StorageMark::bare) {
            continue;
        }
        bool const is_in_roster = ((std::meta::dealias(^^Owners) == member) || ...);
        if (!is_in_roster) {
            ++missing;
        }
    }
    return missing;
}
static_assert(count_marked_classes_with_no_row<^^::foundation::core>(Roster{}) == 0);
static_assert(count_marked_classes_with_no_row<^^::foundation::alloc>(Roster{}) == 0);
static_assert(count_marked_classes_with_no_row<^^::foundation::alloc>(LendRoster<>{}) == 2);

// The two walks find a gap: a roster with no owner leaves each state of the
// home with no row.
static_assert(count_states_with_no_row(LendRoster<>{}) > 0);
static_assert(count_states_with_no_row(LendRoster<Words, List>{}) == count_states_with_no_row(LendRoster<>{}));
static_assert(count_states_with_no_row(LendRoster<Heap>{}) + 1 == count_states_with_no_row(LendRoster<>{}));

// The walk of the marked classes finds a class with a mark that the roster
// lacks, and it reads no class with no mark.
static_assert(count_marked_classes_with_no_row<^^standin_owners>(LendRoster<>{}) == 2);
static_assert(count_marked_classes_with_no_row<^^standin_owners>(LendRoster<standin_owners::Keeper>{}) == 1);
static_assert(
    count_marked_classes_with_no_row<^^standin_owners>(LendRoster<standin_owners::Keeper, standin_owners::Holder>{})
    == 0);

}  // namespace foundation::core::detail::lend_table_checks
