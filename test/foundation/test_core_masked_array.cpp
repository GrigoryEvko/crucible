// Tests of foundation/core/Array.h: MaskedArray and mint_masked_array.  The
// model of the masked reads and writes runs as a property of
// fixy/check/Property.h, which shrinks a failure to a small input.

#include <foundation/core/Array.h>

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>

#include "property_main.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::FixedList;
using ::foundation::core::MaskedArray;
using ::foundation::core::MaskedCount;
using ::foundation::core::mint_masked_array;

// The masked count of a number that a test states as a power of two.
[[nodiscard]] MaskedCount masked_count_of(std::size_t count) noexcept {
    return MaskedCount::check(count).expect("the test states a power of two");
}

// A slot of three atomic cells, as an open-addressing table holds it.  It
// does not copy and does not move.
struct PinnedSlot {
    ::foundation::core::Atomic<std::uint64_t> key{};
    ::foundation::core::Atomic<std::uint64_t> row{};
    ::foundation::core::Atomic<std::uint64_t> value{};
};

// The allocation tag passes the gate of the mint, and a different tag does
// not.  A pinned slot passes the gate of the masked array, and not the gate
// of the heap array, which copies a fill.
static_assert(::foundation::core::CanMintMaskedArray<std::uint64_t, 8, ::foundation::effects::Alloc>);
static_assert(!::foundation::core::CanMintMaskedArray<std::uint64_t, 8, ::foundation::effects::IO>);
static_assert(!std::is_copy_constructible_v<PinnedSlot> && !std::is_move_constructible_v<PinnedSlot>);
static_assert(::foundation::core::CanMintMaskedArray<PinnedSlot, 64, ::foundation::effects::Alloc>);
static_assert(!::foundation::core::CanMintHeapArray<PinnedSlot, 64, ::foundation::effects::Alloc>);

// The count of live Counted objects.  An array must end each element one
// time and leak none.
int live_elements = 0;

class Counted {
public:
    Counted() noexcept { ++live_elements; }
    Counted(Counted const&) = delete;
    Counted& operator=(Counted const&) = delete;
    ~Counted() { --live_elements; }

    int label = 0;
};

// The array that a call gives back by reference.  The rule use-after-move
// does not read through it.
template <class Array>
[[nodiscard]] Array& through(Array& array) noexcept {
    return array;
}

// An empty array: the source of a move.  The array has no public default
// constructor, so a move is the one road to an empty array outside an Option
// and a holder Keyed.
template <class T>
[[nodiscard]] MaskedArray<T> emptied_array() noexcept {
    MaskedArray<T> source =
        mint_masked_array<T>(::foundation::effects::testing::test().alloc, MaskedCount::constant<1>());
    MaskedArray<T> const taken{std::move(through(source))};
    CRUCIBLE_FATAL_INVARIANT(taken.size() == 1);
    return std::move(through(source));
}

void test_empty_array() {
    static_assert(!std::is_default_constructible_v<MaskedArray<std::uint64_t>>);
    MaskedArray<std::uint64_t> const empty = emptied_array<std::uint64_t>();
    CRUCIBLE_FATAL_INVARIANT(empty.size() == 0);
    CRUCIBLE_FATAL_INVARIANT(empty.view().size() == 0);
}

// An Option of an array takes no byte more than the array, because the
// emptied state of the array is the empty value of the Option.  A take
// leaves the Option empty, and a move of the Option empties its source.
void test_option_of_an_array() {
    using Slots = MaskedArray<std::uint64_t>;
    static_assert(sizeof(::foundation::core::Option<Slots>) == sizeof(Slots));
    ::foundation::core::Option<Slots> absent{::foundation::core::none};
    CRUCIBLE_FATAL_INVARIANT(absent.is_none());
    ::foundation::core::Option<Slots> held = ::foundation::core::some(
        mint_masked_array<std::uint64_t>(::foundation::effects::testing::test().alloc, MaskedCount::constant<8>()));
    CRUCIBLE_FATAL_INVARIANT(held.is_some_and([](Slots const& slots) noexcept { return slots.size() == 8; }));
    ::foundation::core::Option<Slots> moved{std::move(through(held))};
    CRUCIBLE_FATAL_INVARIANT(through(held).is_none() && moved.is_some());
    ::foundation::core::Option<Slots> const taken = moved.take();
    CRUCIBLE_FATAL_INVARIANT(moved.is_none());
    CRUCIBLE_FATAL_INVARIANT(taken.is_some_and([](Slots const& slots) noexcept { return slots.size() == 8; }));
}

// Writes a word that a death test read, so the read stays in the code of the
// child.  A read whose value no code uses can leave the code.
void keep_read(std::uint64_t word) noexcept {
    ::foundation::core::report(::foundation::core::Sink::Err, "the read gave {}\n", word);
}

// The text of the end of a read of an empty array whose element the door tests.
constexpr ::foundation::core::TextView kEmptyElement{
    "foundation: fatal: an element of a MaskedArray that holds no storage: the array was moved from, or its holder "
    "is empty"};

// An element with no byte.  A read of it reads no memory, so the door of an
// empty array of it tests the storage.
struct NoByte {};

// An empty array has the mask zero, so an element of it, at each key, is the
// element at the address zero.  For an element in the null page, the read
// faults, for a const array and for one that is not (expect_null_read_ends of
// the Check family).  An element with no byte reads no memory, so its door
// ends the process through fatal() (expect_dies).  Each read runs in a child.
void test_element_of_an_empty_array_aborts(::fixy::TestRunnerCtx const& test) {
    MaskedArray<std::uint64_t> empty = emptied_array<std::uint64_t>();
    MaskedArray<std::uint64_t> const fixed_empty = emptied_array<std::uint64_t>();
    MaskedArray<std::uint64_t> source =
        mint_masked_array<std::uint64_t>(::foundation::effects::testing::test().alloc, MaskedCount::constant<4>());
    MaskedArray<std::uint64_t> const target{std::move(through(source))};
    CRUCIBLE_FATAL_INVARIANT(target.size() == 4);
    ::fixy::check::expect_null_read_ends(test, [&empty] noexcept { keep_read(empty.at_masked(0)); });
    ::fixy::check::expect_null_read_ends(test, [&fixed_empty] noexcept { keep_read(fixed_empty.at_masked(5)); });
    ::fixy::check::expect_null_read_ends(test, [&source] noexcept { keep_read(through(source).at_masked(1)); });
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            MaskedArray<NoByte> const no_bytes = emptied_array<NoByte>();
            static_cast<void>(no_bytes.at_masked(3));
        },
        kEmptyElement);
}

// Each count gives that count of zeros, and a key at or past the count reads
// the element of the key modulo the count.
void test_counts_and_wrapping_keys() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::FixedArray<std::size_t, 5> const counts{std::size_t{1}, std::size_t{2}, std::size_t{4},
                                                                std::size_t{64}, std::size_t{1} << 16};
    for (std::size_t const count : counts) {
        MaskedArray<std::uint64_t> array = mint_masked_array<std::uint64_t>(alloc, masked_count_of(count));
        CRUCIBLE_FATAL_INVARIANT(array.size() == count);
        CRUCIBLE_FATAL_INVARIANT(array.view().size() == count);
        for (std::uint64_t const element : array.view()) {
            CRUCIBLE_FATAL_INVARIANT(element == 0);
        }
        for (std::uint64_t position = 0; position < count; ++position) {
            array.set_masked(position, position + 1);
        }
        for (std::uint64_t position = 0; position < count; ++position) {
            CRUCIBLE_FATAL_INVARIANT(array.at_masked(position + count) == position + 1);
            CRUCIBLE_FATAL_INVARIANT(array.at_masked(position + 5 * count) == position + 1);
            CRUCIBLE_FATAL_INVARIANT(array.at_masked(position | (std::uint64_t{1} << 63)) == position + 1);
        }
        // The largest key masks to the last element.
        CRUCIBLE_FATAL_INVARIANT(array.at_masked(~std::uint64_t{0}) == count);
        MaskedArray<std::uint64_t> const& fixed = array;
        CRUCIBLE_FATAL_INVARIANT(fixed.at_masked(count + count - 1) == count);
        // The element door of a const array reads the element of the masked
        // key, and the door gives the result of the body.
        std::uint64_t const last =
            fixed.with_masked(~std::uint64_t{0}, [](std::uint64_t const& element) noexcept { return element; });
        CRUCIBLE_FATAL_INVARIANT(last == count);
    }
}

// The element door of an array that is not const lends an element in place
// only when two threads can write it, and a body that only reads a plain
// element takes the const door.
template <class T>
concept writes_in_place = requires(MaskedArray<T>& array) { array.with_masked(std::uint64_t{0}, [](T&) noexcept {}); };
template <class T>
concept reads_in_place =
    requires(MaskedArray<T>& array) { array.with_masked(std::uint64_t{0}, [](T const&) noexcept {}); };
static_assert(writes_in_place<::foundation::core::Atomic<std::uint64_t>> && writes_in_place<PinnedSlot>);
static_assert(!writes_in_place<std::uint64_t> && reads_in_place<std::uint64_t>);

// The element door writes one element in place at a masked key when two
// threads can write the element (an Atomic cell), and a key with the same low
// bits names the same element.  The door gives the result of the body, and
// its body holds no reference to the element after the call.  A plain element
// has no writer in place: a body that only reads it takes the const door,
// also on an array that is not const.
void test_element_door_writes_in_place() {
    using Cell = ::foundation::core::Atomic<std::uint64_t>;
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    MaskedArray<Cell> cells = mint_masked_array<Cell>(alloc, MaskedCount::constant<8>());
    int const steps = cells.with_masked(2 + 8 * 7, [](Cell& cell) noexcept {
        cell.store_release(16);
        return 1;
    });
    CRUCIBLE_FATAL_INVARIANT(steps == 1);
    CRUCIBLE_FATAL_INVARIANT(cells.at_masked(2).load_acquire() == 16 && cells.at_masked(10).load_acquire() == 16);
    std::uint64_t total = 0;
    for (Cell const& cell : cells.view()) {
        total += cell.load_acquire();
    }
    CRUCIBLE_FATAL_INVARIANT(total == 16);

    MaskedArray<std::uint64_t> words = mint_masked_array<std::uint64_t>(alloc, MaskedCount::constant<8>());
    words.set_masked(3, std::uint64_t{5});
    std::uint64_t const read = words.with_masked(3 + 8, [](std::uint64_t const& word) noexcept { return word; });
    CRUCIBLE_FATAL_INVARIANT(read == 5);
}

// The door of a Ref gives the element at a masked key with no body, when two
// threads can write the element.  Two keys with the same low bits give two
// names of one element, and a write through one of them shows through the other.
template <class T>
concept gives_a_ref = requires(MaskedArray<T>& array) { array.ref_masked(std::uint64_t{0}); };
static_assert(gives_a_ref<::foundation::core::Atomic<std::uint64_t>> && gives_a_ref<PinnedSlot>);
static_assert(!gives_a_ref<std::uint64_t>);

void test_ref_door_names_one_element() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    MaskedArray<PinnedSlot, ::foundation::core::Alloc, 64> slots =
        mint_masked_array<PinnedSlot, 64>(alloc, MaskedCount::constant<8>());
    auto const first = slots.ref_masked(3);
    auto const second = slots.ref_masked(3 + 8 * 5);
    first->key.store_release(7);
    CRUCIBLE_FATAL_INVARIANT(second->key.load_acquire() == 7 && slots.at_masked(3).key.load_acquire() == 7);
    std::uint64_t total = 0;
    for (PinnedSlot const& slot : slots.view()) {
        total += slot.key.load_acquire();
    }
    CRUCIBLE_FATAL_INVARIANT(total == 7);
}

// The update door writes one plain element at a masked key, and a key with the
// same low bits names the same element.  The door gives the result of the
// body, which writes a copy that the door puts back.
void test_update_door_writes_one_element() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    MaskedArray<std::uint64_t> words = mint_masked_array<std::uint64_t>(alloc, MaskedCount::constant<8>());
    int const steps = words.update_masked(2 + 8 * 7, [](std::uint64_t& word) noexcept {
        word |= 16;
        return 1;
    });
    CRUCIBLE_FATAL_INVARIANT(steps == 1);
    CRUCIBLE_FATAL_INVARIANT(words.at_masked(2) == 16 && words.at_masked(10) == 16);
    std::uint64_t total = 0;
    for (std::uint64_t const word : words.view()) {
        total += word;
    }
    CRUCIBLE_FATAL_INVARIANT(total == 16);
}

template <std::size_t Alignment>
void test_alignment() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    for (std::size_t count = 1; count <= 256; count *= 4) {
        MaskedArray<std::uint8_t, ::foundation::core::Alloc, Alignment> bytes =
            mint_masked_array<std::uint8_t, Alignment>(alloc, masked_count_of(count));
        auto const first = bytes.view().get(0).expect("the array holds an element");
        CRUCIBLE_FATAL_INVARIANT(::foundation::core::address_of(first).template is_aligned<Alignment>());
        CRUCIBLE_FATAL_INVARIANT(bytes.size() == count);
    }
}

void test_each_alignment() {
    test_alignment<1>();
    test_alignment<64>();
    test_alignment<4096>();
}

// A table of pinned slots: a write at one key shows at each key with the same
// low bits.
void test_pinned_slots() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    MaskedArray<PinnedSlot, ::foundation::core::Alloc, 64> table =
        mint_masked_array<PinnedSlot, 64>(alloc, MaskedCount::constant<16>());
    CRUCIBLE_FATAL_INVARIANT(table.size() == 16);
    for (PinnedSlot const& slot : table.view()) {
        CRUCIBLE_FATAL_INVARIANT(slot.key.load_acquire() == 0);
        CRUCIBLE_FATAL_INVARIANT(slot.value.load_acquire() == 0);
    }
    table.with_masked(5, [](PinnedSlot& slot) noexcept { slot.key.store_release(0xABCD); });
    table.with_masked(5 + 16 * 3, [](PinnedSlot& slot) noexcept { slot.value.store_release(7); });
    CRUCIBLE_FATAL_INVARIANT(table.at_masked(21).key.load_acquire() == 0xABCD);
    CRUCIBLE_FATAL_INVARIANT(table.at_masked(5).value.load_acquire() == 7);
    CRUCIBLE_FATAL_INVARIANT(table.at_masked(6).key.load_acquire() == 0);
}

// The count of live WideCounted objects.
std::size_t live_wide_elements = 0;

// A counted element at the alignment 256, above that of max_align_t, so its
// storage comes from the aligned door of the allocator.
struct alignas(256) WideCounted {
    WideCounted() noexcept { ++live_wide_elements; }
    WideCounted(WideCounted const&) = delete;
    WideCounted& operator=(WideCounted const&) = delete;
    ~WideCounted() { --live_wide_elements; }

    std::uint64_t word = 0;
};

// The end of an array of an over-aligned element ends each element, and
// gives the storage back with the bytes of its layout.  A build with a
// sanitizer compares these bytes with the bytes of the aligned take, and the
// counts check that no element leaks.
void test_over_aligned_elements_end() {
    static_assert(alignof(WideCounted) == 256 && sizeof(WideCounted) == 256);
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::FixedArray<std::size_t, 3> const counts{std::size_t{1}, std::size_t{8}, std::size_t{64}};
    for (std::size_t const count : counts) {
        {
            MaskedArray<WideCounted> const slots = mint_masked_array<WideCounted>(alloc, masked_count_of(count));
            CRUCIBLE_FATAL_INVARIANT(live_wide_elements == count && slots.size() == count);
            auto const first = slots.view().get(0).expect("the array holds an element");
            CRUCIBLE_FATAL_INVARIANT(::foundation::core::address_of(first).template is_aligned<256>());
            CRUCIBLE_FATAL_INVARIANT(slots.at_masked(count - 1 + count).word == 0);
        }
        CRUCIBLE_FATAL_INVARIANT(live_wide_elements == 0);
    }
}

// Moves the source into the target through two names, as an alias of two
// references does in a program.  The kind self-move of the rule must-consume
// refuses a self-move that one function names.
[[gnu::noinline]] void move_into(MaskedArray<Counted>& target, MaskedArray<Counted>& source) noexcept {
    target = std::move(source);
}

void test_move_and_destruction_counts() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    {
        MaskedArray<Counted> first = mint_masked_array<Counted>(alloc, MaskedCount::constant<8>());
        CRUCIBLE_FATAL_INVARIANT(live_elements == 8);
        // A Counted neither copies nor moves, so the frame door of the run
        // writes its label.
        first = ::foundation::core::with_mut(std::move(first), [](auto run) noexcept {
            std::size_t position = 0;
            for (Counted& element : run) {
                if (position == 3) element.label = 30;
                ++position;
            }
        });

        // A move gives the storage to the target and leaves the source empty.
        MaskedArray<Counted> second{std::move(first)};
        CRUCIBLE_FATAL_INVARIANT(live_elements == 8);
        CRUCIBLE_FATAL_INVARIANT(second.size() == 8);
        CRUCIBLE_FATAL_INVARIANT(second.at_masked(11).label == 30);

        // The assignment ends each element that the target held.
        MaskedArray<Counted> third = mint_masked_array<Counted>(alloc, MaskedCount::constant<2>());
        CRUCIBLE_FATAL_INVARIANT(live_elements == 10);
        third = std::move(second);
        CRUCIBLE_FATAL_INVARIANT(live_elements == 8);
        CRUCIBLE_FATAL_INVARIANT(third.size() == 8);
        CRUCIBLE_FATAL_INVARIANT(third.at_masked(3).label == 30);

        move_into(third, third);
        CRUCIBLE_FATAL_INVARIANT(live_elements == 8);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[move-destruction-counts](moved-use): a move of an object into itself through two names keeps the object")
        CRUCIBLE_FATAL_INVARIANT(third.size() == 8);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }
    CRUCIBLE_FATAL_INVARIANT(live_elements == 0);
}

// A masked count is a power of two from 1 to its most elements.  The check
// gives none for zero, for a count that is no power of two, and for a count
// past the most elements, so no mint sees such a count.  The mask of a count
// is the count less one.
void test_counts_check() {
    ::foundation::core::FixedArray<std::size_t, 6> const refused{std::size_t{0},       std::size_t{3},
                                                                 std::size_t{6},       std::size_t{1000},
                                                                 std::size_t{1} << 32, (std::size_t{1} << 31) + 1};
    for (std::size_t const count : refused) {
        CRUCIBLE_FATAL_INVARIANT(MaskedCount::check(count).is_none());
    }
    ::foundation::core::FixedArray<std::size_t, 4> const admitted{std::size_t{1}, std::size_t{2}, std::size_t{1024},
                                                                  std::size_t{1} << 31};
    for (std::size_t const count : admitted) {
        MaskedCount const checked = masked_count_of(count);
        CRUCIBLE_FATAL_INVARIANT(checked.raw() == count && checked.mask() == count - 1);
    }
    static_assert(MaskedCount::kMostElements == std::size_t{1} << 31);
    static_assert(MaskedCount::constant<1>().mask() == 0);
    static_assert(sizeof(::foundation::core::Option<MaskedCount>) == sizeof(std::size_t));
}

// One write of the property of a MaskedArray: a key and a value.
struct MaskedWrite {
    std::uint64_t key = 0;
    std::uint64_t value = 0;
};

// The most writes and the most reads of one run, and the count of the runs:
// about 8192 writes and 8192 reads, at 32 of each in a run on average.
inline constexpr std::size_t kMaxMaskedSteps = 64;
inline constexpr std::uint64_t kMaskedRuns = 256;

// The property: for a random power-of-two count and random keys, a write at
// a key reads back at each key with the same low bits.  A plain array that the
// test indexes with key % count is the model.  A run draws its writes and its
// reads before the frame of the model opens, so a failure shrinks to a short
// sequence.
void test_agrees_with_plain_model(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(
        test, plan, "a MaskedArray agrees with a plain array at each key modulo the count", RunCount{kMaskedRuns},
        [](Draw& draw) noexcept {
            std::size_t const count = std::size_t{1} << draw.integer<std::size_t>(0, 11);
            FixedList<MaskedWrite, kMaxMaskedSteps> const writes = draw.list<kMaxMaskedSteps>([](Draw& inner) noexcept {
                std::uint64_t const key = inner.word();
                std::uint64_t const value = inner.word();
                return MaskedWrite{.key = key, .value = value};
            });
            FixedList<std::uint64_t, kMaxMaskedSteps> const reads =
                draw.list<kMaxMaskedSteps>([](Draw& inner) noexcept { return inner.word(); });
            ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
            MaskedArray<std::uint64_t> array = mint_masked_array<std::uint64_t>(alloc, masked_count_of(count));
            ::foundation::core::HeapArray<std::uint64_t> model = ::foundation::core::mint_heap_array(
                alloc,
                ::foundation::core::HeapCount<std::uint64_t>::expect_fits(count, "the count of the test fits a layout"),
                std::uint64_t{0});
            model = ::foundation::core::with_mut(std::move(model), [&array, &writes, count](auto cells) noexcept {
                for (MaskedWrite const& write : writes) {
                    array.set_masked(write.key, write.value);
                    auto cell = cells.get_mut(write.key % count).expect("a key modulo the count is below the count");
                    *cell = write.value;
                }
            });
            bool is_agreed = true;
            for (std::uint64_t const key : reads) {
                is_agreed = is_agreed
                         && array.at_masked(key)
                                == *model.get(key % count).expect("a key modulo the count is below the count");
            }
            return is_agreed;
        });
}

// The value doors: set_masked puts a value at the masked key, exchange_masked
// gives the old element back, and update_masked gives the body a copy and puts
// it back.  A key past the count wraps through the mask.
void test_value_doors() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    MaskedArray<std::uint64_t> words = mint_masked_array<std::uint64_t>(alloc, MaskedCount::constant<4>());
    std::uint64_t const nine = 9;
    words.set_masked(1, nine);
    words.set_masked(6, std::uint64_t{5});
    CRUCIBLE_FATAL_INVARIANT(words.at_masked(1) == 9);
    CRUCIBLE_FATAL_INVARIANT(words.at_masked(2) == 5);
    std::uint64_t const old = words.exchange_masked(5, 11);
    CRUCIBLE_FATAL_INVARIANT(old == 9);
    CRUCIBLE_FATAL_INVARIANT(words.at_masked(1) == 11);
    std::uint64_t const sum = words.update_masked(2, [](std::uint64_t& word) noexcept {
        word += 3;
        return word;
    });
    CRUCIBLE_FATAL_INVARIANT(sum == 8);
    CRUCIBLE_FATAL_INVARIANT(words.at_masked(2) == 8);
    CRUCIBLE_FATAL_INVARIANT(words.at_masked(0) == 0);
    CRUCIBLE_FATAL_INVARIANT(words.at_masked(3) == 0);

    // An element with an end: set_masked ends the old one, and exchange_masked
    // gives it back whole.
    using Inner = ::foundation::core::HeapArray<int>;
    MaskedArray<Inner> nested = mint_masked_array<Inner>(alloc, MaskedCount::constant<2>());
    nested.set_masked(0,
                      ::foundation::core::mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<3>(), 1));
    nested.set_masked(0,
                      ::foundation::core::mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<2>(), 4));
    Inner const taken = nested.exchange_masked(
        2, ::foundation::core::mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<1>(), 6));
    CRUCIBLE_FATAL_INVARIANT(taken.size() == 2);
    CRUCIBLE_FATAL_INVARIANT(nested.at_masked(0).size() == 1);
}

// The count of the move assignments of AssignCounted.
int assignments = 0;

// An element whose move and end run no code of a caller, and whose move
// assignment is code of its own.  MoveRunsCode reads no assignment.
class AssignCounted {
public:
    AssignCounted() noexcept = default;
    explicit AssignCounted(int label) noexcept : label_{label} {}
    AssignCounted(AssignCounted&&) noexcept = default;
    AssignCounted& operator=(AssignCounted&& other) noexcept {
        ++assignments;
        label_ = other.label_;
        return *this;
    }
    AssignCounted(AssignCounted const&) = delete("an element of the test only moves");
    AssignCounted& operator=(AssignCounted const&) = delete("an element of the test only moves");
    ~AssignCounted() = default;

    [[nodiscard]] int label() const noexcept { return label_; }

private:
    int label_ = 0;
};
static_assert(!::foundation::core::MoveRunsCode<AssignCounted>);

// An element whose move assignment is code.  update_masked puts the copy back
// while the array holds its storage, so it takes only a trivially copyable
// element, and this one has no update_masked.
struct AssignedWithCode {
    int value = 0;
    AssignedWithCode() noexcept = default;
    AssignedWithCode(AssignedWithCode const&) noexcept = default;
    AssignedWithCode(AssignedWithCode&&) noexcept = default;
    AssignedWithCode& operator=(AssignedWithCode const&) noexcept = default;
    AssignedWithCode& operator=(AssignedWithCode&& other) noexcept {
        value = other.value;
        return *this;
    }
    ~AssignedWithCode() = default;
};
static_assert(::foundation::core::UpdatableElement<AssignedWithCode>);
static_assert(!::foundation::core::HeapUpdatableElement<AssignedWithCode>);
template <class Element>
concept HasUpdateMasked = requires(MaskedArray<Element>& array) { array.update_masked(0, [](Element&) noexcept {}); };
static_assert(!HasUpdateMasked<AssignedWithCode> && HasUpdateMasked<std::uint64_t>);

// exchange_masked and set_masked of an element whose move runs no code of a
// caller end the moved-from element in its slot and start the value there.
// They run no assignment of the element, because an assignment can reach the
// array through a second name while the array holds its storage.
void test_exchange_runs_no_assignment() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    MaskedArray<AssignCounted> array = mint_masked_array<AssignCounted>(alloc, MaskedCount::constant<2>());
    AssignCounted const held = array.exchange_masked(2, AssignCounted{5});
    array.set_masked(3, AssignCounted{6});
    CRUCIBLE_FATAL_INVARIANT(held.label() == 0 && assignments == 0);
    CRUCIBLE_FATAL_INVARIANT(array.at_masked(0).label() == 5 && array.at_masked(1).label() == 6);
}

// A value door of an empty array works on the element at the address zero, as
// at_masked does, so its access faults.  The exchange reads the old element
// before it writes, and the update copies the element before its body runs.
void test_value_door_of_an_empty_array_aborts(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_null_read_ends(test, [] noexcept {
        MaskedArray<std::uint64_t> empty = emptied_array<std::uint64_t>();
        empty.set_masked(0, std::uint64_t{1});
    });
    ::fixy::check::expect_null_read_ends(test, [] noexcept {
        MaskedArray<std::uint64_t> empty = emptied_array<std::uint64_t>();
        keep_read(empty.exchange_masked(0, std::uint64_t{1}));
    });
    ::fixy::check::expect_null_read_ends(test, [] noexcept {
        MaskedArray<std::uint64_t> empty = emptied_array<std::uint64_t>();
        empty.update_masked(0, [](std::uint64_t& element) noexcept { element = 1; });
    });
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    test_value_doors();
    test_value_door_of_an_empty_array_aborts(test);
    test_exchange_runs_no_assignment();
    test_empty_array();
    test_option_of_an_array();
    test_element_of_an_empty_array_aborts(test);
    test_counts_and_wrapping_keys();
    test_element_door_writes_in_place();
    test_ref_door_names_one_element();
    test_update_door_writes_one_element();
    test_each_alignment();
    test_pinned_slots();
    test_move_and_destruction_counts();
    test_over_aligned_elements_end();
    test_counts_check();
    test_agrees_with_plain_model(test, plan);
    return 0;
}
