// The compile-time checks of foundation/alloc/Demand.h.

#include <foundation/alloc/Demand.h>

#include <foundation/alloc/PageOwners.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/ChunkQueue.h>
#include <foundation/core/Columns.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Grow.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/core/SmallList.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>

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
static_assert(memory_answer_v<Counted>.unbounded != std::meta::info{});
static_assert(most_memory_of<Bounded>() == heap_of(4096));
static_assert(most_memory_of<Nested>() == heap_of(4096 + 128));
static_assert(most_memory_of<Deep>() == heap_of(32 + 4 * 896));

// An array of values and a sum: each element counts, and the largest alternative.
static_assert(most_memory_of<Constant[3]>() == heap_of(3 * (896 + 4096)));
static_assert(most_memory_of<core::Option<core::Box<Inner>>>() == heap_of(896));
static_assert(most_memory_of<core::OneOf<core::Box<Inner>, Bounded>>() == heap_of(4096));
static_assert(!HasMemoryBound<core::Option<Counted>>);

// A class that hides its release has no bound, until it states one.
static_assert(!HasMemoryBound<Hiding> && !HasMemoryBound<core::Option<Hiding>> && HasMemoryBound<Stating>);
static_assert(!HasMemoryBound<HidingBesideAnOwner> && most_memory_of<EndingItsParts>() == heap_of(896));
static_assert(!HasMemoryBound<Growing> && !HasMemoryBound<Small>);
// A list ends its elements in a body, and each element counts.
static_assert(most_memory_of<core::FixedList<core::Box<Inner>, 4>>() == heap_of(4 * 896));

// A borrow holds no block.
static_assert(most_memory_of<core::View<Constant>>() == MemoryBound{});

// The pages of a page owner are own pages.
static_assert(most_memory_of<Paged>() == MemoryBound{.own_pages = core::ByteCount{std::size_t{4096}}});
static_assert(most_memory_of<PageArray<std::uint64_t, 1024>>().own_pages.raw() == 8192);

// A queue of chunks: 600 rows can start at the last row of a chunk of 256, so they lie in at
// most four chunks.  The directory of four slots stands beside the one of two slots.
struct Queued final {
    static constexpr core::ElementCount most_rows{std::size_t{600}};
    core::ChunkQueue<256, std::uint64_t> rows;
};
static_assert(most_memory_of<Queued>() == heap_of(4 * 2048 + 32 + 16));
static_assert(!HasMemoryBound<core::ChunkQueue<256, std::uint64_t>>);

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
static_assert(count_slots_of<core::Box<Inner>, core::Box<Inner>>().raw() == 1);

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
static_assert(bound_part<Shelf>().contents.raw() == 9);
static_assert(bound_part<Shelf, Hand, Constant>().contents.raw() == 9 + 3 + 1);
static_assert(bound_part<Shelf, Hand, Constant>().memory
              == MemoryBound{.heap = core::ByteCount{std::size_t{13 * 896}},
                             .own_pages = whole_pages(core::ByteCount{std::size_t{800}})});

}  // namespace foundation::alloc
