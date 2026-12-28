// Tests of foundation/core/Keyed.h: the holder of an owner and of the one key
// of its frames.  Each test is a correct use that compiles and runs.
//
//   a member holder     a class holds a table as a member, grows it, writes a
//                       slot in place, clears it and gives the storage away
//   a second holder     a body builds a second holder of the same class, and
//                       that holder opens only its own owner
//   two brands          a body of one holder captures a holder of a second
//                       brand and opens its frame
//   a nest of five      five holders of five brands in one class: each body
//                       names the holders that it opens next
//   a heap array        the element door, read, the read door, fill, replace
//                       and take
//   a masked array      the element door at a masked key, fill and the read
//                       door
//   a fixed heap array  a holder that builds its array in place from a maker:
//                       the element door, the frame door, read, the read door
//                       and size, as a local and as a member
//   a minted holder     the local holders of mint_keyed: each mint call gives
//                       a class of its own, so a nest of frames names no
//                       brand, also across two instances of a function
//                       template
//   a typed callable    a body calls a closure that it captures by reference
//   a data address      the element and the arm hold a RunAddress, and the
//                       value doors copy it
//   the value doors     read, write, read_masked, write_masked, with_view and
//                       indices of each kind, and a write past the count of
//                       a heap array, which ends the process

#include <foundation/core/Keyed.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/AlignedBytes.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Array.h>
#include <foundation/core/DataAddress.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Index.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace core = ::foundation::core;

struct TableBrand final {};
struct OtherBrand final {};
struct WordsBrand final {};

using Table = core::Keyed<core::MaskedArray<std::uint64_t>, TableBrand>;
using OtherTable = core::Keyed<core::MaskedArray<std::uint64_t>, OtherBrand>;

[[nodiscard]] core::MaskedArray<std::uint64_t> mint_storage(std::size_t count) noexcept {
    return core::mint_masked_array<std::uint64_t>(
        ::foundation::effects::testing::test().alloc,
        core::MaskedCount::check(count).expect("the test states a power of two"));
}

// The count of live Counted objects.  A holder must end each element one time
// and leak none.
int live_counted = 0;

class Counted {
public:
    explicit Counted(int label) noexcept : label_{label} { ++live_counted; }
    Counted(Counted const& other) noexcept : label_{other.label_} { ++live_counted; }
    Counted& operator=(Counted const& other) noexcept {
        label_ = other.label_;
        return *this;
    }
    ~Counted() { --live_counted; }

    [[nodiscard]] int label() const noexcept { return label_; }

private:
    int label_ = 0;
};

// A class that holds a keyed table as a member, as the state of the trace
// build does.  It holds no key and no proof.
class TableHolder {
public:
    // The table takes count new slots, each zero.
    void grow(std::size_t count) noexcept { table_.replace(mint_storage(count)); }

    // Adds value and the count of the table to the slot of key, in place, and
    // gives the sum.  The body takes the count by value, before the door.
    [[nodiscard]] std::uint64_t add(std::uint64_t key, std::uint64_t value) noexcept {
        return table_.with_masked(key, [value, count = table_.size()](std::uint64_t& slot) noexcept {
            slot += value + count;
            return slot;
        });
    }

    // The body captures a member of this class that is no holder.
    [[nodiscard]] std::uint64_t add_call(std::uint64_t key) noexcept {
        return table_.with_masked(key, [&calls = calls_](std::uint64_t& slot) noexcept {
            calls += 1;
            slot += calls;
            return slot;
        });
    }

    // The body builds a second holder of the same class.  The second holder
    // opens its own owner, and it gets new storage of its own.  The result is
    // true when the slot of this holder kept its value.
    [[nodiscard]] bool open_second_holder() noexcept {
        return table_.with_masked(0, [](std::uint64_t& slot) noexcept {
            Table other{mint_storage(8)};
            slot = 1;
            other.with_masked(0, [](std::uint64_t& again) noexcept { again = 2; });
            bool const wrote_other = other.read_masked(0) == 2;
            other.replace(mint_storage(8));
            return wrote_other && slot == 1 && other.read_masked(0) == 0;
        });
    }

    void clear() noexcept { table_.fill(0); }

    [[nodiscard]] core::MaskedArray<std::uint64_t> give() noexcept { return table_.take(); }

    [[nodiscard]] Table const& table() const noexcept { return table_; }

private:
    Table table_{};
    std::uint64_t calls_ = 0;
};

void test_member_holder() {
    TableHolder holder{};
    CRUCIBLE_FATAL_INVARIANT(holder.table().size() == 0);
    holder.grow(8);
    CRUCIBLE_FATAL_INVARIANT(holder.table().size() == 8);
    CRUCIBLE_FATAL_INVARIANT(holder.add(11, 5) == 13 && holder.add(3, 2) == 23);
    CRUCIBLE_FATAL_INVARIANT(holder.table().read_masked(3) == 23 && holder.table().read_masked(4) == 0);
    CRUCIBLE_FATAL_INVARIANT(holder.add_call(4) == 1 && holder.add_call(4) == 3);
    CRUCIBLE_FATAL_INVARIANT(holder.open_second_holder());
    CRUCIBLE_FATAL_INVARIANT(holder.table().read_masked(0) == 1);
    holder.clear();
    CRUCIBLE_FATAL_INVARIANT(holder.table().read_masked(3) == 0 && holder.table().size() == 8);
    core::MaskedArray<std::uint64_t> const given = holder.give();
    CRUCIBLE_FATAL_INVARIANT(given.size() == 8 && holder.table().size() == 0);
    holder.grow(16);
    CRUCIBLE_FATAL_INVARIANT(holder.table().size() == 16 && holder.add(19, 1) == 17);
}

// A body of a door of one holder captures a holder of a second brand, and
// opens its frame.
void test_two_brands() {
    Table first{mint_storage(8)};
    OtherTable second{mint_storage(8)};
    first.with_masked(1, [&second](std::uint64_t& slot) noexcept {
        slot = 5;
        second.with_masked(1, [value = slot](std::uint64_t& inner) noexcept { inner = value + 1; });
    });
    CRUCIBLE_FATAL_INVARIANT(first.read_masked(1) == 5 && second.read_masked(1) == 6);
}

struct EntriesBrand final {};
struct MetasBrand final {};
struct ScopesBrand final {};
struct CallsBrand final {};
struct DepthsBrand final {};

// Five arrays of one batch, each in a holder of its own brand.
struct Batch {
    core::Keyed<core::FixedArray<std::uint64_t, 4>, EntriesBrand> entries{};
    core::Keyed<core::FixedArray<std::uint32_t, 4>, MetasBrand> metas{};
    core::Keyed<core::FixedArray<std::uint64_t, 4>, ScopesBrand> scopes{};
    core::Keyed<core::FixedArray<std::uint64_t, 4>, CallsBrand> calls{};
    core::Keyed<core::FixedArray<std::uint8_t, 4>, DepthsBrand> depths{};
};

// Writes each element of the five arrays in one nest of five frames, and gives
// the count of the elements that it wrote.  Each body names the holders that
// it opens next, and the runs of the frames around it.  No body captures the
// batch, because the batch holds the holder of the frame around the body.
[[nodiscard]] std::uint64_t write_batch(Batch& batch, std::uint64_t seed) noexcept {
    return batch.entries.with_mut([seed, &metas = batch.metas, &scopes = batch.scopes, &calls = batch.calls,
                                   &depths = batch.depths](auto entries) noexcept {
        return metas.with_mut([seed, &scopes, &calls, &depths, &entries](auto meta_starts) noexcept {
            return scopes.with_mut([seed, &calls, &depths, &entries, &meta_starts](auto scope_hashes) noexcept {
                return calls.with_mut(
                    [seed, &depths, &entries, &meta_starts, &scope_hashes](auto callsite_hashes) noexcept {
                        return depths.with_mut(
                            [seed, &entries, &meta_starts, &scope_hashes, &callsite_hashes](auto depth_run) noexcept {
                                std::uint64_t written = 0;
                                for (std::uint64_t& entry : entries) {
                                    entry = seed;
                                    written += 1;
                                }
                                for (std::uint32_t& meta : meta_starts) {
                                    meta = 2;
                                    written += 1;
                                }
                                for (std::uint64_t& scope : scope_hashes) {
                                    scope = seed + 3;
                                    written += 1;
                                }
                                for (std::uint64_t& callsite : callsite_hashes) {
                                    callsite = seed + 4;
                                    written += 1;
                                }
                                for (std::uint8_t& depth : depth_run) {
                                    depth = 5;
                                    written += 1;
                                }
                                return written;
                            });
                    });
            });
        });
    });
}

void test_nest_of_five() {
    Batch batch{};
    CRUCIBLE_FATAL_INVARIANT(write_batch(batch, 7) == 20);
    CRUCIBLE_FATAL_INVARIANT(batch.entries.read(core::index<3>()) == 7 && batch.metas.read(core::index<0>()) == 2);
    CRUCIBLE_FATAL_INVARIANT(batch.scopes.read(core::index<1>()) == 10 && batch.calls.read(core::index<2>()) == 11);
    CRUCIBLE_FATAL_INVARIANT(batch.depths.read(core::index<3>()) == 5);
    batch.entries.with_element(core::index<1>(), [](std::uint64_t& entry) noexcept { entry |= 8; });
    CRUCIBLE_FATAL_INVARIANT(batch.entries.read(core::index<1>()) == 15 && batch.entries.size() == 4);
    std::uint64_t const total = batch.entries.with_view([](core::View<std::uint64_t const, 4> entries) noexcept {
        std::uint64_t sum = 0;
        for (std::uint64_t const entry : entries) {
            sum += entry;
        }
        return sum;
    });
    CRUCIBLE_FATAL_INVARIANT(total == 36);
}

// The doors of a holder of a HeapArray: the element door writes the element
// at a position below the count in place, and runs the none arm at or past the
// count.  read gives a copy of an element, and no value at or past the count,
// and the read door lends the View of the elements.
void test_heap_array() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    core::Keyed<core::HeapArray<std::uint64_t>, WordsBrand> words{
        core::mint_heap_array(alloc, core::HeapCount<std::uint64_t>::constant<4>(), std::uint64_t{1})};
    int const steps = words.with_element(
        2,
        [](std::uint64_t& word) noexcept {
            word |= 16;
            return 1;
        },
        [] noexcept { return 0; });
    int const missed = words.with_element(
        4, [](std::uint64_t& word) noexcept { return static_cast<int>(word); }, [] noexcept { return -1; });
    CRUCIBLE_FATAL_INVARIANT(steps == 1 && missed == -1);
    std::uint64_t const total = words.with_view([](core::View<std::uint64_t const> run) noexcept {
        std::uint64_t sum = 0;
        for (std::uint64_t const word : run) {
            sum += word;
        }
        return sum;
    });
    CRUCIBLE_FATAL_INVARIANT(total == 20 && words.size() == 4);
    std::uint64_t const third = words.with_view(
        [](core::View<std::uint64_t const> run) noexcept { return *run.get(2).expect("the holder holds four words"); });
    CRUCIBLE_FATAL_INVARIANT(third == 17);
    CRUCIBLE_FATAL_INVARIANT(words.read(2).expect("the holder holds four words") == 17 && words.read(4).is_none());
    words.fill(3);
    CRUCIBLE_FATAL_INVARIANT(words.read(0).expect("the holder holds four words") == 3);
    words.replace(core::mint_heap_array(alloc, core::HeapCount<std::uint64_t>::constant<1>(), std::uint64_t{2}));
    CRUCIBLE_FATAL_INVARIANT(words.read(0).expect("the fresh array holds one word") == 2 && words.read(1).is_none());
    core::HeapArray<std::uint64_t> const given = words.take();
    CRUCIBLE_FATAL_INVARIANT(given.size() == 1 && words.size() == 0);
}

// The doors of a local holder of a MaskedArray: the element door writes the
// element at the masked key in place, and fill writes each element.
void test_masked_array() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    struct SlotsBrand final {};
    core::Keyed<core::MaskedArray<std::uint32_t>, SlotsBrand> table{
        core::mint_masked_array<std::uint32_t>(alloc, core::MaskedCount::constant<8>())};
    table.with_masked(11, [](std::uint32_t& slot) noexcept { slot = 9; });
    CRUCIBLE_FATAL_INVARIANT(table.read_masked(3) == 9 && table.read_masked(11) == 9 && table.read_masked(4) == 0);
    auto const& read_only = table;
    CRUCIBLE_FATAL_INVARIANT(read_only.with_masked(19, [](std::uint32_t const& slot) noexcept { return slot; }) == 9);
    table.fill(6);
    std::uint32_t const total = table.with_view([](core::View<std::uint32_t const> run) noexcept {
        std::uint32_t sum = 0;
        for (std::uint32_t const slot : run) {
            sum += slot;
        }
        return sum;
    });
    CRUCIBLE_FATAL_INVARIANT(total == 48);
}

struct RingBrand final {};
struct CursorsBrand final {};

// A class that holds a holder of a FixedHeapArray as a member.  The array does
// not move, so the holder builds it in place from the maker of the array.  The
// second holder has a brand of its own, so a body of the ring opens it.
class RingHolder {
public:
    explicit RingHolder(::foundation::effects::Alloc alloc) noexcept
        : ring_{core::fixed_heap_array_owner<std::uint64_t, 8>, alloc, std::uint64_t{1}} {}

    // Writes value to each word of the ring and counts the frame in the first
    // cursor, in a nest of two frames.  Gives the sum of the words.
    [[nodiscard]] std::uint64_t write_each(std::uint64_t value) noexcept {
        return ring_.with_mut([value, &cursors = cursors_](auto words) noexcept {
            cursors.with_element(core::index<0>(), [](std::uint32_t& cursor) noexcept { cursor += 1; });
            std::uint64_t sum = 0;
            for (std::uint64_t& word : words) {
                word = value;
                sum += word;
            }
            return sum;
        });
    }

    [[nodiscard]] std::uint64_t word(core::Index<8> position) const noexcept { return ring_.read(position); }
    [[nodiscard]] std::uint32_t frames() const noexcept { return cursors_.read(core::index<0>()); }

private:
    core::Keyed<core::FixedHeapArray<std::uint64_t, 8>, RingBrand> ring_;
    core::Keyed<core::FixedArray<std::uint32_t, 2>, CursorsBrand> cursors_{};
};

// The doors of a holder of a FixedHeapArray: the element door and the frame
// door write the elements in place, on the heap, and read, the read door and
// size read them.  The end of the holder ends each element one time.
void test_fixed_heap_array() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    core::Keyed<core::FixedHeapArray<std::uint64_t, 8>, RingBrand> ring{core::fixed_heap_array_owner<std::uint64_t, 8>,
                                                                        alloc, std::uint64_t{1}};
    CRUCIBLE_FATAL_INVARIANT(ring.size() == 8 && ring.read(core::index<7>()) == 1);
    std::uint64_t const written = ring.with_element(core::index<2>(), [](std::uint64_t& word) noexcept {
        word |= 16;
        return word;
    });
    CRUCIBLE_FATAL_INVARIANT(written == 17 && ring.read(core::index<2>()) == 17 && ring.read(core::index<3>()) == 1);
    std::uint64_t const sum = ring.with_mut([](auto words) noexcept {
        std::uint64_t total = 0;
        for (std::uint64_t& word : words) {
            word += 1;
            total += word;
        }
        return total;
    });
    std::uint64_t const read = ring.with_view([](core::View<std::uint64_t const, 8> words) noexcept {
        std::uint64_t total = 0;
        for (std::uint64_t const word : words) {
            total += word;
        }
        return total;
    });
    std::size_t const count =
        ring.with_view([](core::View<std::uint64_t const, 8> words) noexcept { return words.size(); });
    CRUCIBLE_FATAL_INVARIANT(sum == 32 && read == 32 && count == 8);

    // A holder of an array with an alignment of its own.
    struct LinesBrand final {};
    core::Keyed<core::FixedHeapArray<std::uint64_t, 4, 64>, LinesBrand> lines{
        core::fixed_heap_array_owner<std::uint64_t, 4, 64>, alloc, std::uint64_t{6}};
    lines.with_element(core::index<3>(), [](std::uint64_t& word) noexcept { word += 1; });
    CRUCIBLE_FATAL_INVARIANT(lines.size() == 4 && lines.read(core::index<3>()) == 7
                             && lines.read(core::index<0>()) == 6);

    // A Counted has an end of its own, so it has no value read: the read door
    // reads its label in place.
    struct ItemsBrand final {};
    {
        core::Keyed<core::FixedHeapArray<Counted, 3>, ItemsBrand> items{core::fixed_heap_array_owner<Counted, 3>, alloc,
                                                                        Counted{4}};
        int const first_label =
            items.with_view([](core::View<Counted const, 3> run) noexcept { return run.at(core::index<2>()).label(); });
        CRUCIBLE_FATAL_INVARIANT(live_counted == 3 && first_label == 4);
        items.with_element(core::index<1>(), [](Counted& item) noexcept { item = Counted{5}; });
        int const second_label =
            items.with_view([](core::View<Counted const, 3> run) noexcept { return run.at(core::index<1>()).label(); });
        CRUCIBLE_FATAL_INVARIANT(live_counted == 3 && second_label == 5);
    }
    CRUCIBLE_FATAL_INVARIANT(live_counted == 0);

    RingHolder holder{alloc};
    CRUCIBLE_FATAL_INVARIANT(holder.word(core::index<5>()) == 1 && holder.frames() == 0);
    CRUCIBLE_FATAL_INVARIANT(holder.write_each(3) == 24 && holder.write_each(4) == 32);
    CRUCIBLE_FATAL_INVARIANT(holder.word(core::index<5>()) == 4 && holder.frames() == 2);
}

// The local holders of mint_keyed.  Each mint call gives a holder of a class of
// its own, so a body of one holder names the holders that it opens next, with
// no named brand.
void test_mint_local_holders() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    auto words = core::mint_keyed(core::fixed_array_owner<std::uint64_t, 4>);
    auto copied = core::mint_keyed(core::fixed_array_owner<int, 3>, core::FixedArray<int, 3>{1, 2, 3});
    auto ring = core::mint_keyed(core::fixed_heap_array_owner<std::uint64_t, 8>, alloc, std::uint64_t{2});
    CRUCIBLE_FATAL_INVARIANT(words.size() == 4 && words.read(core::index<3>()) == 0);
    CRUCIBLE_FATAL_INVARIANT(copied.read(core::index<0>()) == 1 && copied.read(core::index<2>()) == 3);
    CRUCIBLE_FATAL_INVARIANT(ring.size() == 8 && ring.read(core::index<7>()) == 2);

    std::uint64_t const total = words.with_mut([&copied, &ring](auto word_run) noexcept {
        return copied.with_mut([&ring, &word_run](auto copied_run) noexcept {
            return ring.with_mut([&word_run, &copied_run](auto ring_run) noexcept {
                std::uint64_t sum = 0;
                for (std::uint64_t& word : word_run) {
                    word = 5;
                    sum += word;
                }
                for (int& value : copied_run) {
                    value += 1;
                    sum += 1;
                }
                for (std::uint64_t& slot : ring_run) {
                    slot += 1;
                    sum += slot;
                }
                return sum;
            });
        });
    });
    CRUCIBLE_FATAL_INVARIANT(total == 20 + 3 + 24);
    CRUCIBLE_FATAL_INVARIANT(words.read(core::index<0>()) == 5 && copied.read(core::index<1>()) == 3);
    CRUCIBLE_FATAL_INVARIANT(ring.read(core::index<0>()) == 3);

    // Two mint calls with one maker give two classes, so a body of the element
    // door of the first holder opens the element door of the second one.
    auto other = core::mint_keyed(core::fixed_array_owner<std::uint64_t, 4>);
    words.with_element(core::index<1>(), [&other](std::uint64_t& word) noexcept {
        word += 1;
        other.with_element(core::index<1>(), [&word](std::uint64_t& inner) noexcept { inner = word + 1; });
    });
    CRUCIBLE_FATAL_INVARIANT(words.read(core::index<1>()) == 6 && other.read(core::index<1>()) == 7);

    // The end of a minted holder ends each element one time.
    {
        auto items = core::mint_keyed(core::fixed_heap_array_owner<Counted, 2>, alloc, Counted{8});
        int const label =
            items.with_view([](core::View<Counted const, 2> run) noexcept { return run.at(core::index<1>()).label(); });
        CRUCIBLE_FATAL_INVARIANT(live_counted == 2 && label == 8);
    }
    CRUCIBLE_FATAL_INVARIANT(live_counted == 0);
}

// The turn of a call of a function that calls itself one time.
enum class Turn : unsigned char {
    outer,
    inner
};

struct NoHolder final {};

// A function template whose mint call depends on no template parameter: its
// instances have one class of a holder.  The inner call opens a frame of the
// holder of the outer call, which holds no frame at that time.  Gives 78 when
// the inner call wrote 77 into the outer holder.
[[nodiscard]] int write_outer_holder(Turn turn, auto& outer) noexcept {
    auto holder = core::mint_keyed(core::fixed_array_owner<int, 4>);
    using Holder = decltype(holder);
    if (turn == Turn::outer) {
        int const inner = write_outer_holder(Turn::inner, holder);
        return inner + holder.read(core::index<0>());
    }
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(outer)>, Holder>) {
        outer.with_mut([](auto run) noexcept {
            for (int& element : run) {
                element = 77;
            }
        });
        return 1;
    } else {
        return 0;
    }
}

// A function template whose mint call depends on its parameter: each instance
// has a class of a holder of its own.  A body of the holder of the inner
// instance captures the holder of the outer instance and opens its frame.  The
// outer instance holds no frame at that time, and a body of its own holder
// cannot reach that holder.  Gives 6 when each instance wrote its holder.
template <int Depth>
[[nodiscard]] int write_through_two_instances(auto& outer) noexcept {
    auto holder = core::mint_keyed(core::fixed_array_owner<int, 4 + 0 * sizeof(outer)>);
    if constexpr (Depth == 0) {
        int const inner = write_through_two_instances<1>(holder);
        return inner + holder.read(core::index<0>());
    } else {
        static_assert(!std::is_same_v<std::remove_cvref_t<decltype(outer)>, decltype(holder)>);
        return holder.with_mut([&outer](auto run) noexcept {
            outer.with_mut([](auto inner) noexcept {
                for (int& element : inner) {
                    element = 2;
                }
            });
            int sum = 0;
            for (int& element : run) {
                element = 1;
                sum += element;
            }
            return sum;
        });
    }
}

void test_mint_in_a_function_template() {
    NoHolder none{};
    CRUCIBLE_FATAL_INVARIANT(write_outer_holder(Turn::outer, none) == 78);
    CRUCIBLE_FATAL_INVARIANT(write_through_two_instances<0>(none) == 6);
}

// replace gives the holder the elements of a fresh array and ends the old
// elements.  take gives the array back, and the holder is then empty and takes
// new storage.  The end of a holder ends each element that it holds.
void test_replace_and_take() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    struct ItemsBrand final {};
    {
        core::Keyed<core::HeapArray<Counted>, ItemsBrand> items{
            core::mint_heap_array(alloc, core::HeapCount<Counted>::constant<3>(), Counted{1})};
        CRUCIBLE_FATAL_INVARIANT(live_counted == 3);
        items.replace(core::mint_heap_array(alloc, core::HeapCount<Counted>::constant<2>(), Counted{2}));
        CRUCIBLE_FATAL_INVARIANT(live_counted == 2 && items.size() == 2);
        int const fresh_label = items.with_view([](core::View<Counted const> run) noexcept {
            return run.get(1).expect("the fresh array holds two items")->label();
        });
        CRUCIBLE_FATAL_INVARIANT(fresh_label == 2);
        core::HeapArray<Counted> const given = items.take();
        CRUCIBLE_FATAL_INVARIANT(items.size() == 0 && given.size() == 2 && live_counted == 2);
        items.replace(core::mint_heap_array(alloc, core::HeapCount<Counted>::constant<4>(), Counted{3}));
        int const label =
            items.with_element(0, [](Counted& item) noexcept { return item.label(); }, [] noexcept { return 0; });
        CRUCIBLE_FATAL_INVARIANT(label == 3 && live_counted == 6);
    }
    CRUCIBLE_FATAL_INVARIANT(live_counted == 0);
}

// A body that captures a closure by reference calls it inside the frame.  The
// gates read each capture of the closure, and this one reaches no holder and
// no erased object.  It is the control of the fixtures of the gate of an
// erased object: the same call through a CallRef or an ErasedAddress does not
// compile.
void test_typed_callable_in_a_body() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    Table table{mint_storage(8)};
    std::uint64_t calls = 0;
    auto count_call = [&calls]() noexcept { ++calls; };
    table.with_masked(3, [&count_call](std::uint64_t& slot) noexcept {
        count_call();
        slot = 1;
    });
    core::Keyed<core::HeapArray<std::uint32_t>, WordsBrand> words{
        core::mint_heap_array(alloc, core::HeapCount<std::uint32_t>::constant<4>(), std::uint32_t{0})};
    words.with_element(
        2,
        [&count_call](std::uint32_t& slot) noexcept {
            count_call();
            slot = 2;
        },
        [] noexcept {});
    CRUCIBLE_FATAL_INVARIANT(calls == 2 && table.read_masked(3) == 1);
    CRUCIBLE_FATAL_INVARIANT(words.read(2).expect("the holder holds four words") == 2);
}

// A holder of data addresses, as the address column of a pool.  The element
// and the arm hold a RunAddress.  Its pointer names bytes of data, and the
// class states that, so the gate of an erased object admits the holder and the
// arm.
void test_data_address_column() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    using Address = core::Option<core::RunAddress>;
    struct ColumnBrand final {};
    ::foundation::AlignedBytes pool =
        ::foundation::mint_aligned_bytes_zeroed(alloc, ::foundation::alloc::BlockBytes<64>::constant<64>());
    Address const address = core::mint_run_address(pool.view(), 4);
    core::Keyed<core::HeapArray<Address>, ColumnBrand> column{
        core::mint_heap_array(alloc, core::HeapCount<Address>::constant<4>(), Address{})};
    column.write(1, address);
    CRUCIBLE_FATAL_INVARIANT(address.is_some() && column.read(1).expect("the column holds four slots") == address);
    // The value doors copy an element that holds an address of the pool.  The
    // copy names the bytes of the pool, and no byte of the column.
    column.write(2, address);
    CRUCIBLE_FATAL_INVARIANT(column.read(2).expect("the column holds four slots") == address);
    CRUCIBLE_FATAL_INVARIANT(column.read(0).expect("the column holds four slots").is_none());
    CRUCIBLE_FATAL_INVARIANT(column.read(4).is_none());
}

// The value doors and the read door of each kind.  A value read gives a copy,
// and a position read gives no value at or past the count.  A value write
// puts a value at a place, and the read door lends the View of the const
// elements for the time of its body.
void test_value_doors() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    core::Keyed<core::HeapArray<std::uint64_t>, WordsBrand> words{
        core::mint_heap_array(alloc, core::HeapCount<std::uint64_t>::constant<4>(), std::uint64_t{1})};
    words.write(2, 9);
    std::uint64_t const copied = words.read(2).expect("the holder holds four words");
    words.write(2, 11);
    CRUCIBLE_FATAL_INVARIANT(copied == 9 && words.read(2).expect("the holder holds four words") == 11);
    CRUCIBLE_FATAL_INVARIANT(words.read(4).is_none());
    std::uint64_t const total = words.with_view([](core::View<std::uint64_t const> run) noexcept {
        std::uint64_t sum = 0;
        for (std::uint64_t const word : run) {
            sum += word;
        }
        return sum;
    });
    CRUCIBLE_FATAL_INVARIANT(total == 14);

    struct SlotsBrand final {};
    core::Keyed<core::MaskedArray<std::uint32_t>, SlotsBrand> table{
        core::mint_masked_array<std::uint32_t>(alloc, core::MaskedCount::constant<8>())};
    table.write_masked(11, 4);
    CRUCIBLE_FATAL_INVARIANT(table.read_masked(3) == 4 && table.read_masked(11) == 4 && table.read_masked(4) == 0);
    std::size_t const slots = table.with_view([](core::View<std::uint32_t const> run) noexcept { return run.size(); });
    CRUCIBLE_FATAL_INVARIANT(slots == 8);

    auto line = core::mint_keyed(core::fixed_array_owner<std::uint32_t, 4>);
    for (core::Index<4> const index : line.indices()) {
        line.write(index, static_cast<std::uint32_t>(index.raw()) + 1);
    }
    CRUCIBLE_FATAL_INVARIANT(line.read(core::index<3>()) == 4 && line.read(std::size_t{4}).is_none());
    CRUCIBLE_FATAL_INVARIANT(line.read(std::size_t{0}).expect("the line holds four elements") == 1);
    std::uint32_t const line_sum = line.with_view([](core::View<std::uint32_t const, 4> run) noexcept {
        std::uint32_t sum = 0;
        for (std::uint32_t const element : run) {
            sum += element;
        }
        return sum;
    });
    CRUCIBLE_FATAL_INVARIANT(line_sum == 10);

    auto ring = core::mint_keyed(core::fixed_heap_array_owner<std::uint64_t, 8>, alloc, std::uint64_t{2});
    ring.write(core::index<5>(), 3);
    std::uint64_t const ring_sum = ring.with_view([](core::View<std::uint64_t const, 8> run) noexcept {
        std::uint64_t sum = 0;
        for (std::uint64_t const word : run) {
            sum += word;
        }
        return sum;
    });
    CRUCIBLE_FATAL_INVARIANT(ring_sum == 17 && ring.read(core::index<5>()) == 3 && ring.read(std::size_t{7}).is_some());
}

// A value write at or past the count of a heap array ends the process, as the
// value door of the array does.  The write runs in a child through
// expect_dies of the Check family.
void test_write_past_the_count(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            core::Keyed<core::HeapArray<std::uint64_t>, WordsBrand> words{
                core::mint_heap_array(::foundation::effects::testing::test().alloc,
                                      core::HeapCount<std::uint64_t>::constant<4>(), std::uint64_t{1})};
            words.write(4, 2);
        },
        core::TextView{"an exchange at the position 4 of a HeapArray of 4 elements"});
}

}  // namespace

int main() {
    test_member_holder();
    test_two_brands();
    test_nest_of_five();
    test_heap_array();
    test_masked_array();
    test_fixed_heap_array();
    test_mint_local_holders();
    test_mint_in_a_function_template();
    test_replace_and_take();
    test_typed_callable_in_a_body();
    test_data_address_column();
    test_value_doors();
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    test_write_past_the_count(test);
    return 0;
}
