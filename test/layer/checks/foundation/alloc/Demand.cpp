// The compile-time checks of foundation/alloc/Demand.h.

#include <foundation/alloc/Demand.h>

#include <foundation/alloc/Layout.h>
#include <foundation/alloc/PageOwners.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/ChunkQueue.h>
#include <foundation/core/Columns.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Grow.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/core/SlotMap.h>
#include <foundation/core/SmallList.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

namespace demand_check {

struct Inner final {
    core::FixedArray<std::uint8_t, 800> bytes{};
};

// The three ways of a block: one object, a constant count and a count of the run time.
struct Constant final {
    core::Box<Inner> one;
    core::FixedHeapArray<std::uint32_t, 1000> many;
    int plain = 0;
};
struct Counted final {
    core::HeapArray<std::uint64_t> values;
};
struct Bounded final {
    static constexpr core::ElementCount most_rows{std::size_t{512}};
    core::HeapArray<std::uint64_t> values;
};
// A nested class with its own count keeps it.
struct Nested final {
    static constexpr core::ElementCount most_rows{std::size_t{16}};
    Bounded own;
    core::HeapArray<std::uint64_t> values;
};
// The blocks of the elements of a block count too.
struct Deep final {
    static constexpr core::ElementCount most_rows{std::size_t{4}};
    core::HeapArray<core::Box<Inner>> boxes;
};
struct Paged final {
    PageBox<Inner> object;
};
// A destructor with work that no part explains can give a block back that the walk does not see.
struct Hiding final {
    core::View<int> run{};
    ~Hiding() { run = core::View<int>{}; }
};
struct Stating final {
    core::View<int> run{};
    ~Stating() { run = core::View<int>{}; }
    [[nodiscard]] static consteval MemoryBound most_memory() noexcept { return MemoryBound{}; }
};
// An owner among the parts does not explain the body, unless the class says that the body ends
// only its parts.  A class with no body needs no statement.
struct HidingBesideAnOwner final {
    core::Box<Inner> one;
    core::View<int> run{};
    ~HidingBesideAnOwner() { run = core::View<int>{}; }
};
struct[[= core::ends_only_its_parts{}]] EndingItsParts final {
    core::Box<Inner> one;
    core::View<int> run{};
    ~EndingItsParts() { run = core::View<int>{}; }
};
// The owners that grow: an old and a new block live at one time.
struct Growing final {
    static constexpr core::ElementCount most_rows{std::size_t{1000}};
    core::GrowText text;
};
struct Small final {
    static constexpr core::ElementCount most_rows{std::size_t{100}};
    core::SmallList<std::uint32_t, 4> list;
};

constexpr MemoryBound heap_of(std::size_t bytes) noexcept { return MemoryBound{.heap = core::ByteCount{bytes}}; }

using detail::WalkGap;
// True when the walk has no number for a T, for the reason gap.
template <class T>
consteval bool has_gap(WalkGap gap) {
    return !HasMemoryBound<T> && memory_answer_v<T>.gap == gap;
}

}  // namespace demand_check

using namespace demand_check;

// A value with no block has the bound zero.
static_assert(most_memory_of<int>() == MemoryBound{} && most_memory_of<Inner>() == MemoryBound{});
static_assert(most_memory_of<core::Option<int>>() == MemoryBound{});
// A block takes the slot of its size class: 896 bytes hold 800, and 4,096 bytes hold 4,000.
static_assert(most_memory_of<core::Box<Inner>>() == heap_of(896));
static_assert(most_memory_of<Constant>() == heap_of(896 + 4096));

// A count of the run time has a bound only from the class that states the most rows, and
// the answer names the class with no bound.
static_assert(!HasMemoryBound<Counted> && !HasMemoryBound<core::HeapArray<std::uint64_t>>);
static_assert(has_gap<Counted>(WalkGap::no_rows) && memory_answer_v<Counted>.culprit != std::meta::info{});
static_assert(most_memory_of<Bounded>() == heap_of(4096));
static_assert(most_memory_of<Nested>() == heap_of(4096 + 128));
static_assert(most_memory_of<Deep>() == heap_of(32 + 4 * 896));

// An array of values and a sum: each element counts, and the largest alternative.
static_assert(most_memory_of<Constant[3]>() == heap_of(3 * (896 + 4096)));
static_assert(most_memory_of<core::Option<core::Box<Inner>>>() == heap_of(896));
static_assert(most_memory_of<core::OneOf<core::Box<Inner>, Bounded>>() == heap_of(4096));
static_assert(!HasMemoryBound<core::Option<Counted>>);

// A class that hides its release has no bound, until it states one.
static_assert(has_gap<Hiding>(WalkGap::hidden_release) && !HasMemoryBound<core::Option<Hiding>>);
static_assert(HasMemoryBound<Stating>);
static_assert(has_gap<HidingBesideAnOwner>(WalkGap::hidden_release)
              && most_memory_of<EndingItsParts>() == heap_of(896));
static_assert(has_gap<Growing>(WalkGap::no_slots) && has_gap<Small>(WalkGap::no_slots));
// A list ends its elements in a body, and each element counts.
static_assert(most_memory_of<core::FixedList<core::Box<Inner>, 4>>() == heap_of(4 * 896));

// A statement whose form is wrong has no number, and no count of a class around it takes its place.
namespace demand_check {
struct PlainRows final {
    static constexpr std::size_t most_rows = 100000;
    core::HeapArray<std::uint64_t> values;
};
class PrivateRows final {
    static constexpr core::ElementCount most_rows{std::size_t{100000}};
    core::HeapArray<std::uint64_t> values_;

public:
    explicit PrivateRows(core::HeapArray<std::uint64_t> values) noexcept
        : values_{static_cast<decltype(values)&&>(values)} {}
};
struct ZeroRows final {
    static constexpr core::ElementCount most_rows{std::size_t{0}};
    core::HeapArray<std::uint64_t> values;
};
struct WrongMemory final {
    core::Box<Inner> one;
    [[nodiscard]] static consteval std::size_t most_memory() noexcept { return 64; }
};
struct WrongHeapBytes final {
    core::Box<Inner> one;
    [[nodiscard]] static consteval std::size_t most_heap_bytes(core::ElementCount rows) noexcept { return rows.raw(); }
};
template <class T>
struct Around16 final {
    static constexpr core::ElementCount most_rows{std::size_t{16}};
    T held;
};
// Parts in words that forget their loss, or that state no place.
struct NoLossStated final {
    using value_type = core::Box<Inner>;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = core::ElementCount{std::size_t{64}}};
    }
    core::FixedArray<std::uint64_t, 64> words{};
};
struct NoPlaces final {
    using value_type = core::Box<Inner>;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.when_full = FullAnswer::grows};
    }
    core::FixedArray<std::uint64_t, 64> words{};
};
}  // namespace demand_check
static_assert(has_gap<PlainRows>(WalkGap::wrong_rows) && has_gap<Around16<PlainRows>>(WalkGap::wrong_rows));
static_assert(has_gap<Around16<PrivateRows>>(WalkGap::wrong_rows) && has_gap<ZeroRows>(WalkGap::zero_rows));
static_assert(has_gap<WrongMemory>(WalkGap::wrong_memory) && has_gap<WrongHeapBytes>(WalkGap::wrong_heap_bytes));
static_assert(has_gap<NoLossStated>(WalkGap::wrong_places) && has_gap<NoPlaces>(WalkGap::wrong_places));

// No derived class inherits a statement.  The base keeps its number, and the walk reads the rest.
namespace demand_check {
struct Frame {
    core::HeapArray<std::uint64_t> values;
    [[nodiscard]] static consteval MemoryBound most_memory() noexcept { return heap_of(4096); }
};
struct PictureFrame final : Frame {
    core::Box<Inner> picture;
};
struct RowsBase {
    static constexpr core::ElementCount most_rows{std::size_t{4}};
    core::HeapArray<std::uint64_t> values;
};
struct MoreRows final : RowsBase {
    core::HeapArray<std::uint64_t> more;
};
}  // namespace demand_check
static_assert(most_memory_of<PictureFrame>() == heap_of(4096 + 896));
static_assert(most_memory_of<RowsBase>() == heap_of(32) && has_gap<MoreRows>(WalkGap::no_rows));

// The bytes of a block do not wrap: a count past the largest layout has no number.
namespace demand_check {
struct Wide final {
    core::FixedArray<std::uint64_t, 6> words{};
};
template <class T, std::size_t Rows>
struct ManyRows final {
    static constexpr core::ElementCount most_rows{Rows};
    core::HeapArray<T> values;
};
}  // namespace demand_check
static_assert(has_gap<ManyRows<std::uint64_t, std::size_t{1} << 61>>(WalkGap::too_large));
static_assert(has_gap<ManyRows<Wide, 384307168202282326>>(WalkGap::too_large));
static_assert(has_gap<ManyRows<Wide, std::size_t{1} << 36>>(WalkGap::too_large));

// An array behind a mask has a power of two of slots.
namespace demand_check {
struct Masked final {
    static constexpr core::ElementCount most_rows{std::size_t{600000}};
    core::MaskedArray<std::uint64_t> slots;
};
}  // namespace demand_check
static_assert(most_memory_of<Masked>() == heap_of(std::size_t{8} << 20));

// A class that holds itself through a block has no number, and the walk ends.
namespace demand_check {
struct Node final {
    core::Option<core::Box<Node>> next;
};
// A pointer has no owner in its type.  A cell of a Box counts as the Box.
template <class T>
struct Keeping final {
    T held{};
};
using Pointing = Keeping<std::add_pointer_t<Inner>>;
struct CellKeeper final {};
struct Cells final {
    core::FixedArray<core::BoxCell<Inner, CellKeeper>, 4> cells{};
};
}  // namespace demand_check
static_assert(has_gap<Node>(WalkGap::nests_too_deep) && has_gap<Pointing>(WalkGap::raw_pointer));
static_assert(most_memory_of<Cells>() == heap_of(4 * 896));

// A borrow holds no block.
static_assert(most_memory_of<core::View<Constant>>() == MemoryBound{});

// The pages of a page owner are own pages, each one the largest base page of the platform.  An
// array with one element more than a page holds takes two of them.
static_assert(most_memory_of<Paged>() == MemoryBound{.own_pages = core::ByteCount{kMostPageBytes}});
static_assert(most_memory_of<PageArray<std::uint64_t, kMostPageBytes / 8 + 1>>().own_pages.raw() == 2 * kMostPageBytes);

// A queue of chunks: 600 rows can start at the last row of a chunk of 256, so they lie in at
// most four chunks.  The directory of four slots stands beside the one of two slots.
struct Queued final {
    static constexpr core::ElementCount most_rows{std::size_t{600}};
    core::ChunkQueue<256, std::uint64_t> rows;
};
static_assert(most_memory_of<Queued>() == heap_of(4 * 2048 + 32 + 16));
static_assert(!HasMemoryBound<core::ChunkQueue<256, std::uint64_t>>);
// A chunk of one row: three rows lie in three chunks.
struct QueuedAlone final {
    static constexpr core::ElementCount most_rows{std::size_t{3}};
    core::ChunkQueue<1, std::uint64_t> rows;
};
static_assert(most_memory_of<QueuedAlone>().heap.raw() >= 3 * sizeof(std::uint64_t));

// The slots for a content in the class of what a side has in hand.
namespace demand_check {
struct EmptyChannel final {};
struct Hand final {
    core::Option<core::Box<Inner>> received;
    core::Option<core::OneOf<core::Box<Inner>, EmptyChannel>> stash;
    // One slot more, which stands one block deeper.
    core::Box<Constant> other;
};
struct DeepHand final {
    core::Box<Hand> hand;
    core::FixedList<core::Box<Inner>, 4> kept;
};
}  // namespace demand_check
static_assert(count_slots_of<core::Box<Inner>, Hand>().raw() == 3);
static_assert(count_slots_of<core::Box<Inner>, DeepHand>().raw() == 3 + 4);
static_assert(count_slots_of<core::Box<Constant>, Hand>().raw() == 1);
static_assert(count_slots_of<core::Box<int>, Hand>().raw() == 0);
static_assert(HoldsNo<Hand, core::Box<int>> && !HoldsNo<Hand, core::Box<Inner>>
              && !HoldsNo<DeepHand, core::Box<Inner>>);
static_assert(count_slots_of<core::Box<Inner>, core::Box<Inner>>().raw() == 1);
// The object of a content out of its Box, its word and its cell are each one slot.  A hand with
// a member that the walk does not know has no count.
namespace demand_check {
struct HandAhead final {
    core::Option<core::Box<Inner>> made;
    core::Option<Inner> ahead{};
    core::BoxWord<Inner, CellKeeper> word{};
    core::FixedArray<core::BoxCell<Inner, CellKeeper>, 2> cells{};
};
struct PointingHand final {
    core::Option<core::Box<Inner>> made;
    Keeping<std::add_pointer_t<void>> other{};
};
template <class Hand>
constexpr WalkGap hand_gap_v = detail::slots_in_(^^core::Box<Inner>, ^^Hand, 0, ^^Hand).gap;
}  // namespace demand_check
static_assert(count_slots_of<core::Box<Inner>, HandAhead>().raw() == 5);
static_assert(hand_gap_v<PointingHand> == WalkGap::raw_pointer
              && hand_gap_v<HidingBesideAnOwner> == WalkGap::hidden_release);
static_assert(hand_gap_v<Deep> == WalkGap::run_in_hand);

// The bound of a part: its own blocks, and the blocks of the contents in its places and in the
// hands of its sides.
namespace demand_check {
struct Shelf final {
    using value_type = core::Box<Inner>;
    static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = core::ElementCount{std::size_t{8}},
                          .kept_empty = core::ElementCount{std::size_t{1}}};
    }
    PageBox<Inner> own;
};
}  // namespace demand_check
// A class that holds a part holds the contents of the part.  A part that wraps another one of the
// same content counts each content one time.
namespace demand_check {
struct Room final {
    Shelf shelf;
};
struct Wrapped final {
    using value_type = Shelf::value_type;
    static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept { return Shelf::place_facts(); }
    Shelf shelf;
};
// A part whose cells are plain words, such as a ring of numbers of blocks, still holds the
// blocks of its contents.  An outer part with fewer places than the inner one hides none.
template <std::size_t Places, class Inside>
struct Words final {
    using value_type = Shelf::value_type;
    static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = core::ElementCount{Places}};
    }
    Inside inside{};
};
// The body of a part can hide a block as each other body.
struct HidingShelf final {
    using value_type = Shelf::value_type;
    static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept { return Shelf::place_facts(); }
    core::View<int> run{};
    ~HidingShelf() { run = core::View<int>{}; }
};
}  // namespace demand_check
static_assert(StatesPlaces<HidingShelf> && !HasMemoryBound<HidingShelf>);
static_assert(most_memory_of<Words<64, int>>() == heap_of(64 * 896));
static_assert(most_memory_of<Words<4, Words<64, int>>>() == heap_of(64 * 896));
static_assert(most_memory_of<Words<64, Words<4, int>>>() == heap_of(64 * 896));
static_assert(count_slots_of<core::Box<Inner>, Words<64, int>>().raw() == 64);
static_assert(most_memory_of<Shelf>().heap.raw() == 9 * 896);
static_assert(most_memory_of<Room>() == most_memory_of<Shelf>());
static_assert(most_memory_of<Wrapped>() == most_memory_of<Shelf>());
static_assert(bound_part<Shelf, EmptyHand, EmptyHand>().contents.raw() == 9);
static_assert(bound_part<Shelf, EmptyHand, EmptyHand>().memory == most_memory_of<Shelf>());
static_assert(bound_part<Shelf, Hand, Constant>().contents.raw() == 9 + 3 + 1);
static_assert(bound_part<Shelf, Hand, Constant>().memory
              == MemoryBound{.heap = core::ByteCount{std::size_t{13 * 896}},
                             .own_pages = whole_pages(core::ByteCount{std::size_t{800}})});
// A part needs no hand when its contents hold no memory, or when its places count the contents in hand.
namespace demand_check {
template <class Content, HandCount InHand>
struct Shelved final {
    using value_type = Content;
    static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = core::ElementCount{std::size_t{8}}, .in_hand = InHand};
    }
};
}  // namespace demand_check
static_assert(bound_part<Shelved<int, HandCount::beside_places>>().contents.raw() == 8);
static_assert(bound_part<Shelved<core::Box<Inner>, HandCount::in_places>>().memory == heap_of(8 * 896));
// A part with many threads on a side gets the hand of each one.
namespace demand_check {
struct Merge final {
    using value_type = core::Box<Inner>;
    static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = core::ElementCount{std::size_t{8}}, .starters = SideCount::many};
    }
};
struct MergeHand final {
    core::Option<core::Box<Inner>> made;
};
}  // namespace demand_check
static_assert(bound_part<Merge, EachOf<MergeHand, 16>, MergeHand>().contents.raw() == 8 + 16 + 1);
// Contents that share a limit take the bytes of all their rows one time, and a Box each.  The
// limit can be a base of the class that counts, which can state fewer rows.
namespace demand_check {
struct RowLimit {
    static constexpr core::ElementCount most_rows{std::size_t{1000}};
};
struct RowCount final : RowLimit {
    std::uint64_t taken = 0;
};
struct SmallerCount final : RowLimit {
    static constexpr core::ElementCount most_rows{std::size_t{10}};
};
struct Rowed final {
    static constexpr core::ElementCount most_rows{std::size_t{1000}};
    using shares_limit_of = RowLimit;
    [[nodiscard]] static consteval core::ByteCount most_shared_heap_bytes(core::ElementCount rows,
                                                                          core::ElementCount contents) noexcept {
        return core::ByteCount{core::strict_add(core::strict_mul(std::size_t{8}, rows.raw()),
                                                core::strict_mul(std::size_t{16}, contents.raw()))};
    }
    core::HeapArray<std::uint64_t> values;
};
struct RowedShelf final {
    using value_type = core::Box<Rowed>;
    static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = core::ElementCount{std::size_t{8}}};
    }
    core::Option<core::Box<Rowed>> kept;
};
struct RowedHand final {
    core::Option<core::Box<Rowed>> made;
};
inline constexpr std::size_t kRowedBox = block_bytes(core::ByteCount{sizeof(Rowed)}).raw();
}  // namespace demand_check
static_assert(bound_part<RowedShelf, EmptyHand, RowedHand, SharedLimit<RowLimit>>().contents.raw() == 9);
static_assert(bound_part<RowedShelf, EmptyHand, RowedHand, SharedLimit<RowLimit>>().memory
              == MemoryBound{.heap = core::ByteCount{9 * kRowedBox + 8 * 1000 + 16 * 9}});
static_assert(bound_part<RowedShelf, EmptyHand, RowedHand, SharedLimit<RowCount>>().memory
              == bound_part<RowedShelf, EmptyHand, RowedHand, SharedLimit<RowLimit>>().memory);
static_assert(bound_part<RowedShelf, EmptyHand, EmptyHand, SharedLimit<SmallerCount>>().memory
              == MemoryBound{.heap = core::ByteCount{8 * kRowedBox + 8 * 10 + 16 * 8}});
// The walk of one content alone still takes the most rows of each.
static_assert(most_memory_of<Rowed>().heap == block_bytes(core::ByteCount{std::size_t{8 * 1000}}));

namespace demand_check {

// A slot map has a bound in an owner that states the most slots of its mint: its values, and the one
// block of the values, of the free indexes and of the generations.  A map of Boxes adds their blocks.
struct SlotTag final {};
struct SlotBrand final {};
struct SlotOwner final {
    static constexpr core::ElementCount most_rows{std::size_t{12}};
};
template <class T>
using SlotsWithin = PartWithin<core::SlotMap<T, SlotTag, SlotBrand>, SlotOwner>;
constexpr core::ByteCount kSlotBlock = block_bytes(core::ByteCount{std::size_t{12 * (8 + 4 + 4)}});

}  // namespace demand_check
static_assert(bound_part<SlotsWithin<std::uint64_t>>().contents.raw() == 12
              && bound_part<SlotsWithin<std::uint64_t>>().memory == MemoryBound{.heap = kSlotBlock});
// The map gives the same bytes for a count of slots that only the run knows.
static_assert(core::SlotMap<std::uint64_t, SlotTag, SlotBrand>::most_block_bytes(
                  core::Quantity<core::unit::Element, std::uint32_t>{12})
              == kSlotBlock);
static_assert(bound_part<SlotsWithin<core::Box<Inner>>, EmptyHand, EmptyHand>().memory.heap.raw()
              == kSlotBlock.raw() + 12 * 896);

}  // namespace foundation::alloc
