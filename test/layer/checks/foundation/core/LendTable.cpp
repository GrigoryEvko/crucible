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
//   Keyed, heap       view, cursor, get        replace, take                   none         flow_kind       open
//   Keyed, masked     view, at_masked          replace, take                   none         flow_kind       open
//   Keyed, fixed      view, at                 none (writes are in place)      none         flow_kind       agrees
//   FixedList         view, cursor, get        append, insert, set, exchange,  none         flow_kind       open
//                                              remove, take_last, clear, drain
//   SlotMap           get(key), cursor, keys   insert, remove                  none         flow_kind       open
//   AlignedBytes      view                     reset                           none         flow_kind       open
//   SmallList         nothing: with_view       append, take_last, clear        none         run_time_guard  agrees
//   GrowText          nothing: with_view       append, clear, freeze           none         run_time_guard  agrees
//   Seat              nothing: step, take      step                            none         run_time_guard  agrees
//   SegmentList       get, last, walk,         none (drain takes an rvalue)    keeps, owns  storage_stays   agrees
//                     segments, cursor
//   LiveList          prefix                   none                            owns         storage_stays   agrees
//   BumpArena         Ref and ArenaRun of make none                            owns         storage_stays   agrees
//   EpochArena        nothing: with_epoch      the end of an epoch             owns         capture_gate    agrees
//   UniqueValue       nothing: value() copies  none                            none         no_borrow       agrees
//   HeapBitSet        nothing: with_keys       none (each change writes in     none         flow_kind       agrees
//                                              place)
//   Box               *box, box->              none (consume takes an rvalue)  none         flow_kind       agrees
//   Hole              nothing                  none (consume takes an rvalue)  none         no_borrow       agrees
//   SwissTableBuffer  ctrl, slots              reset                           none         flow_kind       open
//   Option, plain or  cursor, as_ref(option)   none (take, fill and replace    none         flow_kind       agrees
//   niche                                      write in place)
//   Option, owning    nothing: match, with_mut take, fill, replace             none         run_time_guard  agrees
//   Result, plain     nothing: match           none (a consumer takes an       none         flow_kind       agrees
//                                              rvalue)
//   Result, owning    nothing: match           none (a consumer takes an       none         run_time_guard  agrees
//                                              rvalue)
//   OneOf             get<T>()                 none (with_mut writes in place) none         flow_kind       agrees
//   ArenaFrame        nothing: the FrameRef    none                            none         scope_brand     agrees
//                     of make, in a body
//   ArenaParcel       view<I>()                none                            none         flow_kind       agrees
//   FixedArray, keyed view, cursor, at, get    none (writes take the key)      none         flow_kind       agrees
//   FixedHeapArray,   view, cursor, at         none (writes take the key)      none         flow_kind       agrees
//   keyed
//   UnwrittenBytes    nothing: write           none (fill and write take an    none         key_or_frame    agrees
//                                              rvalue)
//   KeyedBytes        view                     none (no move, no assignment)   none         flow_kind       agrees
//   ChunkSource       the Ref of a record that none (no move, no assignment)   owns         storage_stays   agrees
//                     start_chunk_meta or
//                     start_slab_meta starts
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
//   own header, because this file names only the layer foundation.
//
// The three rows Keyed are the holder template of foundation/core/Keyed.h with
// a HeapArray, a MaskedArray and a FixedArray as its owner.
//
// Rows that open work changes
//   The read doors of Option, Result and OneOf, and the read doors of the
//   keyed owners, change in work that is open.  A series that changes one of
//   them changes its pin in this file.
//
// Open rows
//   A holder Keyed of a HeapArray or of a MaskedArray, and AlignedBytes, give
//   a borrow out beside a door that frees the storage.  A SwissTableBuffer
//   does the same: ctrl() and slots() give a View beside reset(), which gives
//   the allocation back.  A FixedList gives a borrow out beside doors that end
//   an element in storage that stays, and a SlotMap gives one beside remove,
//   which ends an element.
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
//   object, and no door of it gives a borrow.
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
#include <foundation/alloc/Window.h>
#include <foundation/core/ArenaFrame.h>
#include <foundation/core/Array.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Branded.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Grow.h>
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
#include <foundation/core/SlotMap.h>
#include <foundation/core/SmallList.h>
#include <foundation/core/UniqueValue.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/ReflectionList.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::core::detail::lend_table_checks {

// The storage marks that a class states (foundation/core/Owner.h).
enum class StorageMark : std::uint8_t {
    none,
    owns_its_storage,
    keeps_its_blocks,
    keeps_and_owns,
};

// The storage mark of a class, from its annotations.
[[nodiscard]] consteval StorageMark storage_mark_of(std::meta::info owner) {
    bool const does_own = ::foundation::reflect::carries_annotation(owner, ^^owns_its_storage);
    bool const does_keep = ::foundation::reflect::carries_annotation(owner, ^^keeps_its_blocks);
    if (does_own && does_keep) return StorageMark::keeps_and_owns;
    if (does_own) return StorageMark::owns_its_storage;
    return does_keep ? StorageMark::keeps_its_blocks : StorageMark::none;
}

// True when the stated row of an owner agrees with the facts that a type
// gives, and with the rules of the table:
//   1. The stated mark is the mark that the class states.
//   2. An owner with one of the four common read verbs gives a borrow out.
//   3. Storage that stays is a stated fact: the row has a storage mark.
//   4. An owner that gives a borrow out with no storage mark has the flow
//      kinds as its step.
//   5. An open row gives a borrow out, states no storage mark, and has the
//      flow kinds as its step.
//   6. A row has the step no_borrow when the owner gives nothing, and only
//      then.
template <class Owner>
[[nodiscard]] consteval bool holds_row(LendClass lend, StorageMark mark, LendStep step, LendRule rule) {
    if (storage_mark_of(std::meta::dealias(^^Owner)) != mark) return false;
    if (GivesBorrowOut<Owner> && lend != LendClass::gives_out) return false;
    if ((step == LendStep::no_borrow) != (lend == LendClass::gives_nothing)) return false;
    if (step == LendStep::storage_stays && mark == StorageMark::none) return false;
    bool const is_bare_lender = lend == LendClass::gives_out && mark == StorageMark::none;
    if (is_bare_lender && step != LendStep::flow_kind) return false;
    return rule != LendRule::open || is_bare_lender;
}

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
struct[[= ::foundation::brand::arena_member_brand{}]] Member final {};

using Words = FixedArray<int, 4>;
using Heap = HeapArray<int>;
using Masked = MaskedArray<int>;
using FixedHeap = FixedHeapArray<int, 4>;
using Frozen = HeapText;
using KeyedWords = Keyed<HeapArray<int>, RowBrand>;
using KeyedTable = Keyed<MaskedArray<int>, RowBrand>;
using KeyedLine = Keyed<FixedArray<int, 4>, RowBrand>;
using List = FixedList<int, 4>;
using Map = SlotMap<int, MapTag, MapBrand, std::uint32_t>;
using Bytes = ::foundation::AlignedBytes;
using Small = SmallList<int, 4>;
using Grown = GrowText;
using Seated = Seat<int>;
using Segments = SegmentList<int>;
using Live = LiveList<int, ::foundation::SoleWriterProof<LogWriter, AppendRole>>;
using Arena = BumpArena<Family>;
using Epochs = EpochArena<Member>;
using Unique = UniqueValue<int>;
using Bits = HeapBitSet<BitTag>;
using Boxed = Box<int>;
using Holed = Hole<8, 8>;
using Table = ::foundation::SwissTableBuffer<void*>;

// The instances of the sums, the arena frame and the keyed owners.
struct FrameScope final {};
enum class Fault : std::uint8_t {
    broken
};
using PlainOption = Option<int>;
using NicheOption = Option<Ref<int, Family>>;
using OwningOption = Option<Boxed>;
using PlainResult = Result<int, Fault>;
using OwningResult = Result<Boxed, Fault>;
using Sum = OneOf<int, long>;
using Frame = ArenaFrame<Family, FrameScope>;
using Parcel = ArenaParcel<Family, int>;
using KeyedFixed = FixedArray<int, 4, RowBrand>;
using KeyedFixedHeap = FixedHeapArray<int, 4, alignof(int), RowBrand>;
using Unwritten = ::foundation::UnwrittenBytes;
using KeyedBlock = ::foundation::KeyedBytes<RowBrand>;
using Chunks = ::foundation::alloc::ChunkSource;

// The instances of the classes that own no storage.
using Arrow = Link<int, Family>;
using FrameArrow = FrameLink<int, Family>;
using Branded = BrandedView<int, FrameScope>;

// The arrays give a View, a cursor and an element out of a call, and no named
// door of them frees the storage.  Each pin states the four common verbs in
// the two directions, so a new read verb of an owner turns this file red.
static_assert(GivesView<Words> && GivesCursor<Words> && GivesElement<Words> && !GivesMaskedElement<Words>);
static_assert(requires(Words const& words) { words.at(index<0>()); });
static_assert(holds_row<Words>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));

static_assert(GivesView<Heap> && GivesCursor<Heap> && GivesElement<Heap> && !GivesMaskedElement<Heap>);
static_assert(holds_row<Heap>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));

static_assert(GivesView<Masked> && !GivesCursor<Masked> && !GivesElement<Masked> && GivesMaskedElement<Masked>);
static_assert(holds_row<Masked>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));

static_assert(GivesView<FixedHeap> && GivesCursor<FixedHeap> && !GivesElement<FixedHeap>
              && !GivesMaskedElement<FixedHeap>);
static_assert(requires(FixedHeap const& array) { array.at(index<0>()); });
static_assert(holds_row<FixedHeap>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));

static_assert(GivesView<Frozen> && GivesCursor<Frozen> && !GivesElement<Frozen> && !GivesMaskedElement<Frozen>);
static_assert(holds_row<Frozen>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));

// A holder Keyed of a FixedArray gives a View and an element at a proven
// index.  No door of it frees or moves its storage: the check file of
// foundation/core/Keyed.h pins that it has no replace and no take.
static_assert(GivesView<KeyedLine> && !GivesCursor<KeyedLine> && !GivesElement<KeyedLine>
              && !GivesMaskedElement<KeyedLine>);
static_assert(requires(KeyedLine const& line) { line.at(index<0>()); });
static_assert(holds_row<KeyedLine>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));

// The open rows.  A holder Keyed carries the mark of a keyed owner.  The read
// verbs of a holder of a heap array give a borrow out, and replace and take
// free the storage below a View.
static_assert(GivesView<KeyedWords> && GivesCursor<KeyedWords> && GivesElement<KeyedWords>
              && !GivesMaskedElement<KeyedWords>);
static_assert(is_keyed_owner<KeyedWords> && is_keyed_owner<KeyedTable> && is_keyed_owner<KeyedLine>
              && !is_keyed_owner<Heap>);
static_assert(holds_row<KeyedWords>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::open));

static_assert(GivesView<KeyedTable> && !GivesCursor<KeyedTable> && !GivesElement<KeyedTable>
              && GivesMaskedElement<KeyedTable>);
static_assert(holds_row<KeyedTable>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::open));

// A FixedList gives its read verbs beside the doors that end an element.
static_assert(GivesView<List> && GivesCursor<List> && GivesElement<List> && !GivesMaskedElement<List>);
static_assert(requires(List& list) {
    list.take_last();
    list.clear();
});
static_assert(holds_row<List>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::open));

// A SlotMap gives the element of a key, a cursor and its keys beside remove.
static_assert(!GivesView<Map> && GivesCursor<Map> && !GivesElement<Map> && !GivesMaskedElement<Map>);
static_assert(requires(Map const& map, SlotKey<MapTag, MapBrand> key) {
    map.get(key);
    map.keys();
});
static_assert(requires(Map& map, SlotKey<MapTag, MapBrand> key) { map.remove(key); });
static_assert(holds_row<Map>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::open));

// An AlignedBytes gives a View of its block beside reset(), which gives the
// block back.
static_assert(GivesView<Bytes> && !GivesCursor<Bytes> && !GivesElement<Bytes> && !GivesMaskedElement<Bytes>);
static_assert(requires(Bytes& bytes) { bytes.reset(); });
static_assert(holds_row<Bytes>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::open));

// The owners that lend only in a body, with a count or a flag at run time.
template <class Owner>
concept LendsViewToBody = requires(Owner const& owner) { owner.with_view([](auto const&) noexcept {}); };
static_assert(!GivesBorrowOut<Small> && LendsViewToBody<Small>);
static_assert(holds_row<Small>(LendClass::lends_in_body, StorageMark::none, LendStep::run_time_guard,
                               LendRule::agrees));
static_assert(!GivesBorrowOut<Grown> && LendsViewToBody<Grown> && !LendsViewToBody<Words>);
static_assert(holds_row<Grown>(LendClass::lends_in_body, StorageMark::none, LendStep::run_time_guard,
                               LendRule::agrees));
static_assert(!GivesBorrowOut<Seated>);
static_assert(holds_row<Seated>(LendClass::lends_in_body, StorageMark::none, LendStep::run_time_guard,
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

// A UniqueValue gives a copy of its value and no borrow, so no step applies.
static_assert(!GivesBorrowOut<Unique>);
static_assert(std::is_same_v<decltype(std::declval<Unique const&>().value()), int>);
static_assert(holds_row<Unique>(LendClass::gives_nothing, StorageMark::none, LendStep::no_borrow, LendRule::agrees));
static_assert(!holds_row<Words>(LendClass::gives_out, StorageMark::none, LendStep::no_borrow, LendRule::agrees));
static_assert(!holds_row<Unique>(LendClass::gives_nothing, StorageMark::none, LendStep::flow_kind, LendRule::agrees));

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
static_assert(holds_row<Bits>(LendClass::lends_in_body, StorageMark::none, LendStep::flow_kind, LendRule::agrees));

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
static_assert(holds_row<Boxed>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));

// A Hole gives no borrow, and consume takes an rvalue.
static_assert(!GivesBorrowOut<Holed> && !GivesObjectOut<Holed>);
static_assert(ConsumesAnRvalue<Holed> && !ConsumesAnLvalue<Holed>);
static_assert(holds_row<Holed>(LendClass::gives_nothing, StorageMark::none, LendStep::no_borrow, LendRule::agrees));

// A SwissTableBuffer gives the Views of ctrl() and slots() beside reset(),
// which gives the allocation back: an open row.
static_assert(!GivesBorrowOut<Table>);
static_assert(requires(Table const& table) {
    table.ctrl();
    table.slots();
});
static_assert(requires(Table& table) { table.reset(); });
static_assert(holds_row<Table>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::open));

// An Option has three forms.  A plain Option and a niche Option own nothing:
// they give a cursor out, and they count no lend.  An owning Option gives no
// cursor: it lends its payload to an arm and counts the lend.
static_assert(detail::option_form_of<int> == detail::OptionForm::plain);
static_assert(detail::option_form_of<Ref<int, Family>> == detail::OptionForm::niche);
static_assert(detail::option_form_of<Boxed> == detail::OptionForm::owning);
static_assert(!GivesView<PlainOption> && GivesCursor<PlainOption> && !GivesElement<PlainOption>
              && !GivesMaskedElement<PlainOption>);
static_assert(!GivesView<NicheOption> && GivesCursor<NicheOption> && !GivesElement<NicheOption>
              && !GivesMaskedElement<NicheOption>);
static_assert(holds_row<PlainOption>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));
static_assert(holds_row<NicheOption>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));
template <class Owner>
concept GivesPayloadRef = requires(Owner const& owner) { as_ref(owner); };
static_assert(GivesPayloadRef<PlainOption> && GivesPayloadRef<NicheOption> && !GivesPayloadRef<OwningOption>);
static_assert(!GivesBorrowOut<OwningOption>);
static_assert(requires(OwningOption& option) { option.take(); });
static_assert(holds_row<OwningOption>(LendClass::lends_in_body, StorageMark::none, LendStep::run_time_guard,
                                      LendRule::agrees));

// A Result gives none of the four verbs.  It lends a payload to an arm.  A
// Result of plain payloads counts no lend, and the kind borrow-match holds
// the arm.  A Result with an owning payload counts the lend.
static_assert(!GivesBorrowOut<PlainResult> && !GivesBorrowOut<OwningResult>);
static_assert(holds_row<PlainResult>(LendClass::lends_in_body, StorageMark::none, LendStep::flow_kind,
                                     LendRule::agrees));
static_assert(holds_row<OwningResult>(LendClass::lends_in_body, StorageMark::none, LendStep::run_time_guard,
                                      LendRule::agrees));

// A OneOf gives a Ref of its active alternative out through get<T>(), and
// none of the four verbs.
template <class Owner, class Alternative>
concept GivesAlternative = requires(Owner const& owner) { owner.template get<Alternative>(); };
static_assert(!GivesBorrowOut<Sum> && GivesAlternative<Sum, int> && GivesAlternative<Sum, long>);
static_assert(holds_row<Sum>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));

// An ArenaFrame lives in the body of a frame door.  Its make gives a FrameRef
// with the scope brand of the frame, which names no object outside the body.
// No caller builds or copies an ArenaFrame.
static_assert(!GivesBorrowOut<Frame>);
static_assert(!std::is_constructible_v<Frame, BumpArena<Family>&> && !std::is_copy_constructible_v<Frame>);
static_assert(holds_row<Frame>(LendClass::lends_in_body, StorageMark::none, LendStep::scope_brand, LendRule::agrees));

// An ArenaParcel gives the View of a run out through view<I>(), and no door of
// it other than a move and its end frees the arena.
template <class Owner>
concept GivesRunView = requires(Owner const& owner) { owner.template view<0>(); };
static_assert(!GivesBorrowOut<Parcel> && GivesRunView<Parcel>);
static_assert(holds_row<Parcel>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));

// A FixedArray and a FixedHeapArray with a key brand give the read verbs of
// the plain arrays with no key.  Their writes take the key, and no door of
// them frees the storage.
static_assert(GivesView<KeyedFixed> && GivesCursor<KeyedFixed> && GivesElement<KeyedFixed>
              && !GivesMaskedElement<KeyedFixed>);
static_assert(is_keyed_owner<KeyedFixed> && !is_keyed_owner<Words>);
static_assert(holds_row<KeyedFixed>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));
static_assert(GivesView<KeyedFixedHeap> && GivesCursor<KeyedFixedHeap> && !GivesElement<KeyedFixedHeap>
              && !GivesMaskedElement<KeyedFixedHeap>);
static_assert(is_keyed_owner<KeyedFixedHeap> && !is_keyed_owner<FixedHeap>);
static_assert(holds_row<KeyedFixedHeap>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind,
                                        LendRule::agrees));

// An UnwrittenBytes gives no borrow out.  fill and write take the block by
// an rvalue, so the block is in the call while a writer has its bytes.
template <class Owner>
concept FillsAnLvalue = requires(Owner& owner) { owner.fill(std::uint8_t{0}); };
template <class Owner>
concept FillsAnRvalue = requires(Owner&& owner) { static_cast<Owner&&>(owner).fill(std::uint8_t{0}); };
static_assert(!GivesBorrowOut<Unwritten> && FillsAnRvalue<Unwritten> && !FillsAnLvalue<Unwritten>);
static_assert(holds_row<Unwritten>(LendClass::lends_in_body, StorageMark::none, LendStep::key_or_frame,
                                   LendRule::agrees));

// A KeyedBytes gives a View of its block out with no key.  It does not move
// and takes no assignment, and no door of it gives the block back.
static_assert(GivesView<KeyedBlock> && !GivesCursor<KeyedBlock> && !GivesElement<KeyedBlock>
              && !GivesMaskedElement<KeyedBlock>);
static_assert(is_keyed_owner<KeyedBlock> && !std::is_move_constructible_v<KeyedBlock>
              && !std::is_move_assignable_v<KeyedBlock>);
template <class Owner>
concept GivesBlockBack = requires(Owner& owner) { owner.reset(); };
static_assert(GivesBlockBack<Bytes> && !GivesBlockBack<KeyedBlock>);
static_assert(holds_row<KeyedBlock>(LendClass::gives_out, StorageMark::none, LendStep::flow_kind, LendRule::agrees));

// A ChunkSource of the namespace foundation::alloc gives the Ref of a record
// that it starts.  It does not move, and no member of it ends a record or
// gives a page back, which its storage mark states.
template <class Owner>
concept StartsChunkRecord =
    requires(Owner& owner, ::foundation::alloc::ChunkIndex chunk) { owner.start_chunk_meta(chunk); };
static_assert(!GivesBorrowOut<Chunks> && StartsChunkRecord<Chunks>);
static_assert(!std::is_move_constructible_v<Chunks> && !std::is_move_assignable_v<Chunks>);
static_assert(holds_row<Chunks>(LendClass::gives_out, StorageMark::owns_its_storage, LendStep::storage_stays,
                                LendRule::agrees));

// The classes that own no storage.  A Link and a FrameLink give the Ref that
// they hold and a cursor of it, and a BrandedView gives the View that it
// holds.  Each states no storage mark, and its end frees nothing.
template <class Holder>
inline constexpr bool owns_no_storage =
    storage_mark_of(std::meta::dealias(^^Holder)) == StorageMark::none && std::is_trivially_destructible_v<Holder>;
static_assert(!GivesView<Arrow> && GivesCursor<Arrow> && !GivesElement<Arrow> && !GivesMaskedElement<Arrow>);
static_assert(!GivesView<FrameArrow> && GivesCursor<FrameArrow> && !GivesElement<FrameArrow>
              && !GivesMaskedElement<FrameArrow>);
static_assert(GivesView<Branded> && GivesCursor<Branded> && !GivesElement<Branded> && !GivesMaskedElement<Branded>);
static_assert(owns_no_storage<Arrow> && owns_no_storage<FrameArrow> && owns_no_storage<Branded>);
static_assert(!owns_no_storage<Heap> && !owns_no_storage<Segments>);

// The roster: one instance of each owner kind with a pin.
template <class... Owners>
struct LendRoster final {};
using Roster = LendRoster<Words, Heap, Masked, FixedHeap, Frozen, KeyedWords, KeyedTable, KeyedLine, List, Map, Bytes,
                          Small, Grown, Seated, Segments, Live, Arena, Epochs, Unique, Bits, Boxed, Holed, Table,
                          PlainOption, NicheOption, OwningOption, PlainResult, OwningResult, Sum, Frame, Parcel,
                          KeyedFixed, KeyedFixedHeap, Unwritten, KeyedBlock, Chunks>;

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
        if (storage_mark_of(member) == StorageMark::none) {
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
static_assert(count_marked_classes_with_no_row<^^::foundation::alloc>(LendRoster<>{}) == 1);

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
