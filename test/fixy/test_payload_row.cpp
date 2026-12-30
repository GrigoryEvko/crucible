// The payload row extractor, and the sentinel that compiles its wall.
//
// fixy/concurrent/PayloadRow.h is entirely compile-time: the rosters are
// consteval, the answers are type aliases, and the refusal is a
// static_assert.  So this file is first a sentinel — a header whose only
// claims are static_asserts is checked when some translation unit
// includes it.
//
// Beyond that it drives the two things the wall cannot: the roster
// cardinalities, which make a new family a two-place edit a reviewer
// sees, and the rows as runtime objects, so a change that dragged a
// non-trivial default constructor into a Row fails here.
//
// What the extractor refuses is in test/fixy/neg/neg_payload_row_*.

#include <fixy/Core.h>
#include <fixy/concurrent/PayloadRow.h>
#include <foundation/core/Keyed.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <meta>
#include <type_traits>
#include <vector>

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;

int g_failures = 0;

#define EXPECT(cond)                                                               \
    do {                                                                           \
        if (!(cond)) {                                                             \
            std::fprintf(stderr, "FAIL: %s (%s:%d)\n", #cond, __FILE__, __LINE__); \
            ++g_failures;                                                          \
        }                                                                          \
    } while (0)

// The rosters, pinned.  A new family is one roster line plus one pin
// here, which is what puts it in front of a reviewer.  The four rosters
// hold thirty-one entries, because one Graded entry stands for every band
// spelling.  The check file of the header pins the roster of the families
// whose parts are their type arguments.
static_assert(std::size(c::detail::row_carrying_payload_families) == 2,
              "Two families carry a row of their own: a Computation carries the row it was produced under, "
              "and a Capability conveys the effect it authorizes.  A third means a new kind of payload "
              "whose rule has to be written beside its roster entry.");
static_assert(sizeof(c::detail::transparent_payload_families) == 21 * sizeof(std::meta::info),
              "Twenty-one families hide a payload and add nothing.  The Graded entry covers every band spelling. "
              "The ten containers (WriteOnce, FixedArray, HeapArray, HeapColumns, RunSet, ArenaRunSet, "
              "FrameRunSetSlot, ArenaRun, ArenaParcel, std::vector) hide their elements, a Box hides its object, an "
              "Option hides its payload, and a holder Keyed hides its owner.  A new wrapper that unwraps is one line "
              "here.");
static_assert(std::size(c::detail::leaf_payload_families) == 4,
              "Four families are admitted as leaves: a Saturated value, a PackedWord, a BumpArena and a "
              "ForeignAddressKey.  Every entry is a claim that the template hides no effect row, which is why a "
              "leaf needs a line rather than falling through to a default.");

// The row a payload carries is a type, and the types below are the ones
// a stage's admission check compares.  Instantiating each as a runtime
// object is the one thing not already proved by the header's wall.
using BgComp = eff::Computation<eff::Row<eff::Effect::Bg>, int>;

// A slot with a pad of bytes, and a class that holds computations in an
// array.  The walk reads each member.
struct PaddedSlot {
    std::uint32_t id = 0;
    ::fixy::FixedArray<std::uint8_t, 4> pad{};
};

struct HeldComputations {
    ::fixy::FixedArray<BgComp, 2> computations;
};

// The brands of the two holders of the batch below.
struct BatchWordsBrand final {};
struct BatchComputationsBrand final {};

// A batch of two keyed holders, as a message of a pipeline holds its arrays.
// The walk reads the owner of each holder.  A computation has no default
// value, so the test builds no object of the batch.
struct HeldHolders {
    std::uint32_t count = 0;
    ::foundation::core::Keyed<::fixy::FixedArray<std::uint64_t, 4>, BatchWordsBrand> words{};
    ::foundation::core::Keyed<::fixy::FixedArray<BgComp, 2>, BatchComputationsBrand> computations;
};

// A batch whose one holder holds plain words.
struct HeldWords {
    ::foundation::core::Keyed<::fixy::FixedArray<std::uint64_t, 4>, BatchWordsBrand> words{};
};

// The family tag of the arena of the message below.
struct[[= ::foundation::brand::arena_family_brand{}]] MessageArena final {};

// A message that may own an arena, as the region of a build does.
struct HoldsOptionalArena {
    ::fixy::Option<::fixy::Box<::fixy::BumpArena<MessageArena>>> arena{};
    std::uint32_t count = 0;
};

void every_row_is_a_runtime_object() {
    [[maybe_unused]] c::payload_row_t<int> plain{};
    [[maybe_unused]] c::payload_row_t<BgComp> engaged{};
    [[maybe_unused]] c::payload_row_t<eff::Capability<eff::Effect::Alloc, eff::Bg>> conveyed{};
    [[maybe_unused]] c::payload_row_t<::fixy::Secret<BgComp>> through_a_wrapper{};
    [[maybe_unused]] c::payload_row_t<::fixy::Saturated<unsigned>> rostered_leaf{};

    EXPECT(sizeof(plain) >= 1);
    EXPECT(sizeof(engaged) >= 1);

    // The row's own size accessor, read at run time rather than folded.
    EXPECT(decltype(plain)::size == 0);
    EXPECT(decltype(engaged)::size == 1);
    EXPECT(decltype(conveyed)::size == 1);
    EXPECT(decltype(through_a_wrapper)::size == 1);
    EXPECT(decltype(rostered_leaf)::size == 0);
}

// A wrapper stack reports the row at the bottom however deep.  Driving three
// depths at run time pins that the recursion terminates rather than
// answering by accident at one depth.
// The stack is of bands and Stale, because a Secret holds only a payload that
// it can clear, and a computation states no clear door.
void a_wrapper_stack_reports_the_bottom() {
    using D1 = ::fixy::det_safe::NDS<BgComp>;
    using D2 = ::fixy::Stale<D1>;
    using D3 = ::fixy::det_safe::NDS<D2>;

    EXPECT((std::is_same_v<c::payload_row_t<D1>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<D2>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<D3>, eff::Row<eff::Effect::Bg>>));

    // And a stack over a plain value still reports nothing.
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::det_safe::NDS<::fixy::Stale<int>>>, eff::Row<>>));
}

// Each container family hides its elements and adds nothing.  Over an
// element that carries a row, the container carries that row.  Over a
// plain element, it carries the empty row.
void a_container_reports_its_element() {
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::WriteOnce<BgComp>>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::FixedArray<BgComp, 5>>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<std::vector<BgComp>>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::HeapArray<BgComp>>, eff::Row<eff::Effect::Bg>>));
    // A Box hides its one object, so a channel of Box values carries the row
    // of the object.
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::Box<BgComp>>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::Box<std::uint64_t>>, eff::Row<>>));
    // An Option holds its payload by value, so an Option of an owner carries
    // the row of what the owner holds, and an empty Option needs no other row.
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::Option<::fixy::Box<BgComp>>>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::Option<BgComp>>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::Option<std::uint64_t>>, eff::Row<>>));
    EXPECT((std::is_same_v<c::payload_row_t<HoldsOptionalArena>, eff::Row<>>));
    // A RunSet hides the element of each run, so a row of one run reaches
    // the set.
    using ::foundation::core::RunOf;
    using ::foundation::core::RunSet;
    EXPECT((std::is_same_v<c::payload_row_t<RunSet<std::uint16_t, RunOf<std::uint32_t, 0>, RunOf<BgComp, 0>>>,
                           eff::Row<eff::Effect::Bg>>));
    using ::foundation::core::ArenaRunSet;
    EXPECT((std::is_same_v<c::payload_row_t<ArenaRunSet<std::uint16_t, MessageArena, RunOf<BgComp, 0>>>,
                           eff::Row<eff::Effect::Bg>>));

    EXPECT((std::is_same_v<c::payload_row_t<::fixy::WriteOnce<std::uint32_t>>, eff::Row<>>));
    EXPECT((std::is_same_v<c::payload_row_t<RunSet<std::uint16_t, RunOf<std::int64_t, 0>>>, eff::Row<>>));
    EXPECT((std::is_same_v<c::payload_row_t<ArenaRunSet<std::uint16_t, MessageArena, RunOf<std::int64_t, 0>>>,
                           eff::Row<>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::FixedArray<std::int64_t, 5>>, eff::Row<>>));
    // The walk reaches an array that a class holds as a member.  A pad of
    // bytes carries nothing, and an array of computations carries their row.
    EXPECT((std::is_same_v<c::payload_row_t<PaddedSlot>, eff::Row<>>));
    EXPECT((std::is_same_v<c::payload_row_t<HeldComputations>, eff::Row<eff::Effect::Bg>>));
    // A holder Keyed hides its owner, so a holder of an array carries what
    // the elements of the array carry, alone, in a class and in a Box of the
    // class.
    using ::foundation::core::Keyed;
    EXPECT((std::is_same_v<c::payload_row_t<Keyed<::fixy::FixedArray<BgComp, 2>, BatchComputationsBrand>>,
                           eff::Row<eff::Effect::Bg>>));
    EXPECT(
        (std::is_same_v<c::payload_row_t<Keyed<::fixy::FixedArray<std::uint64_t, 4>, BatchWordsBrand>>, eff::Row<>>));
    EXPECT((std::is_same_v<c::payload_row_t<Keyed<::fixy::HeapArray<BgComp>, BatchComputationsBrand>>,
                           eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<HeldHolders>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::Box<HeldHolders>>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<HeldWords>, eff::Row<>>));
    // The batch is an object of the test, and its holders hold their arrays.
    HeldWords const held{};
    EXPECT(held.words.size() == 4);
    EXPECT((
        std::is_same_v<c::payload_row_t<::fixy::HeapArray<unsigned long, ::foundation::core::Alloc, 64>>, eff::Row<>>));
    EXPECT((std::is_same_v<c::payload_row_t<std::vector<std::uint32_t>>, eff::Row<>>));
}

// A message of a pipeline that holds its ops as columns of one count.
struct HeldColumns {
    std::uint32_t count = 0;
    ::fixy::HeapColumns<std::uint64_t, BgComp> ops{};
};

// The parts of a Record and of a FixedColumns are their type arguments, and a
// HeapColumns hides the element of each column.  Over a part that carries a row, the
// family carries that row.
// Over plain parts, it carries the empty row.  The capacity of a FixedColumns
// is a value and holds no row.  A computation has no default value, so the
// column of a FixedColumns holds an Option of one.
void a_product_and_columns_report_each_part() {
    using MaybeBgComp = ::fixy::Option<BgComp>;
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::Record<std::uint32_t, BgComp>>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::Record<std::uint32_t, double>>, eff::Row<>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::HeapColumns<std::uint64_t, BgComp>>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::HeapColumns<std::uint64_t, std::int32_t>>, eff::Row<>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::FixedColumns<4, std::uint64_t, MaybeBgComp>>,
                           eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::FixedColumns<4, std::uint64_t, std::int32_t>>, eff::Row<>>));
    // The walk reaches the columns that a class holds, alone and in a Box of
    // the class, as a channel of Box values carries its messages.
    EXPECT((std::is_same_v<c::payload_row_t<HeldColumns>, eff::Row<eff::Effect::Bg>>));
    EXPECT((std::is_same_v<c::payload_row_t<::fixy::Box<HeldColumns>>, eff::Row<eff::Effect::Bg>>));
}

// payload_effect_row_t is the name the call sites spell.  It must be the
// same projection, not a second one that could drift from it.
void the_two_spellings_agree() {
    EXPECT((std::is_same_v<c::payload_effect_row_t<BgComp>, c::payload_row_t<BgComp>>));
    EXPECT((std::is_same_v<c::payload_effect_row_t<int>, c::payload_row_t<int>>));
    EXPECT((std::is_same_v<c::payload_effect_row_t<::fixy::Secret<BgComp>>, eff::Row<eff::Effect::Bg>>));
}

}  // namespace

int main() {
    every_row_is_a_runtime_object();
    a_wrapper_stack_reports_the_bottom();
    a_container_reports_its_element();
    a_product_and_columns_report_each_part();
    the_two_spellings_agree();

    if (g_failures != 0) {
        std::fprintf(stderr, "test_payload_row: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_payload_row: the roster entries answer for every payload, and the rest are refused\n");
    return 0;
}
