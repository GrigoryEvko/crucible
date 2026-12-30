// The owner of a member (foundation/core/Storage.h): each owner of a block of the
// heap, with each word of a member.
//
// One case names one owner.  The checks at compile time ask each case the same
// questions: no code moves the owner out, only UntilReplaced takes a new block, and a
// word costs no byte.  The run builds each owner from an owner of a function, moves it
// along with its holder, puts it into an Option and ends it.  A Counted element counts the
// live objects, and AddressSanitizer sees a block that ends two times or never.

#include <foundation/AlignedBytes.h>
#include <foundation/Platform.h>
#include <foundation/SwissTableBuffer.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Columns.h>
#include <foundation/core/Grow.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/SegmentList.h>
#include <foundation/core/SlotMap.h>
#include <foundation/core/SmallList.h>
#include <foundation/core/Storage.h>
#include <foundation/core/Text.h>
#include <foundation/core/WholeMove.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace {

namespace core = ::foundation::core;
using core::HandedOn;
using core::Option;
using core::saturating_narrow;
using core::UntilReplaced;
using core::WithHolder;

constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The count of the live Counted objects.
int live_objects = 0;

class Counted final {
public:
    explicit Counted(int value) noexcept : value_{value} { ++live_objects; }
    Counted(Counted&& other) noexcept : value_{other.value_} { ++live_objects; }
    Counted& operator=(Counted&& other) noexcept {
        value_ = other.value_;
        return *this;
    }
    ~Counted() { --live_objects; }

    [[nodiscard]] int value() const noexcept { return value_; }

private:
    int value_ = 0;
};

// One owner in each case: the type for each word, a build of an owner of a function that
// holds a value, the read of that value, and the count of its Counted objects.
struct BoxCase final {
    template <class End>
    using Owner = core::Box<Counted, End>;
    static constexpr int live = 1;
    [[nodiscard]] static core::Box<Counted> make(int value) noexcept { return core::mint_box<Counted>(kAlloc, value); }
    [[nodiscard]] static int read(auto const& owner) noexcept { return owner->value(); }
};

struct HeapArrayCase final {
    template <class End>
    using Owner = core::HeapArray<Counted, End>;
    static constexpr int live = 3;
    [[nodiscard]] static core::HeapArray<Counted> make(int value) noexcept {
        return core::mint_heap_array_with<Counted>(
            kAlloc, core::HeapCount<Counted>::constant<3>(),
            [value](std::size_t position) noexcept { return Counted{value + saturating_narrow<int>(position)}; });
    }
    [[nodiscard]] static int read(auto const& owner) noexcept {
        return owner.get(2).expect("the array holds three elements")->value() - 2;
    }
};

// An array at the alignment of a line, whose place stands before its alignment.
struct AlignedArrayCase final {
    template <class End>
    using Owner = core::HeapArray<int, End, 64>;
    static constexpr int live = 0;
    [[nodiscard]] static core::HeapArray<int, HandedOn, 64> make(int value) noexcept {
        return core::mint_heap_array<int, 64>(kAlloc, core::HeapCount<int, 64>::constant<5>(), value);
    }
    [[nodiscard]] static int read(auto const& owner) noexcept {
        return *owner.get(4).expect("the array holds five elements");
    }
};

struct MaskedArrayCase final {
    template <class End>
    using Owner = core::MaskedArray<int, End>;
    static constexpr int live = 0;
    [[nodiscard]] static core::MaskedArray<int> make(int value) noexcept {
        core::MaskedArray<int> array = core::mint_masked_array<int>(kAlloc, core::MaskedCount::constant<4>());
        array.set_masked(3, value);
        return array;
    }
    [[nodiscard]] static int read(auto const& owner) noexcept {
        return *owner.view().get(3).expect("the array holds four elements");
    }
};

struct SegmentListCase final {
    template <class End>
    using Owner = core::SegmentList<Counted, End>;
    static constexpr int live = 2;
    [[nodiscard]] static core::SegmentList<Counted> make(int value) noexcept {
        core::SegmentList<Counted> list{};
        list.append(kAlloc, Counted{0});
        list.append(kAlloc, Counted{value});
        return list;
    }
    [[nodiscard]] static int read(auto const& owner) noexcept {
        return owner.last().expect("the list holds two elements")->value();
    }
};

// A list in its inline slots, and a list on the heap.
template <std::size_t Count>
struct SmallListCase final {
    template <class End>
    using Owner = core::SmallList<int, 4, End>;
    static constexpr int live = 0;
    [[nodiscard]] static core::SmallList<int, 4> make(int value) noexcept {
        core::SmallList<int, 4> list =
            core::mint_small_list<int, 4>(core::Quantity<core::unit::Element, std::size_t>{Count});
        for (std::size_t position = 0; position < Count; ++position)
            list.append(kAlloc, value).expect("the list has room");
        return list;
    }
    [[nodiscard]] static int read(auto const& owner) noexcept {
        return owner.with_view([](core::View<int const> elements) noexcept {
            return *elements.get(Count - 1).expect("the list holds its elements");
        });
    }
};

struct SlotTag final {};
struct BitSetCase final {
    template <class End>
    using Owner = core::HeapBitSet<SlotTag, End>;
    static constexpr int live = 0;
    [[nodiscard]] static core::HeapBitSet<SlotTag> make(int value) noexcept {
        core::HeapBitSet<SlotTag> set =
            core::mint_heap_bit_set<SlotTag>(kAlloc, core::Quantity<core::unit::Element, std::uint32_t>{200});
        set.set(core::BitId<SlotTag>{saturating_narrow<std::uint32_t>(value)});
        return set;
    }
    [[nodiscard]] static int read(auto const& owner) noexcept {
        for (std::uint32_t id = 0; id < owner.extent().raw(); ++id)
            if (owner.test(core::BitId<SlotTag>{id})) return saturating_narrow<int>(id);
        return -1;
    }
};

struct ColumnsCase final {
    template <class End>
    using Owner = core::HeapColumnsOf<End, Counted, int>;
    static constexpr int live = 2;
    [[nodiscard]] static core::HeapColumns<Counted, int> make(int value) noexcept {
        return core::mint_heap_columns(
            kAlloc, core::ElementCount{2}, [value](std::size_t /*row*/) noexcept { return Counted{value}; },
            [](std::size_t row) noexcept { return saturating_narrow<int>(row); });
    }
    [[nodiscard]] static int read(auto const& owner) noexcept {
        return owner.view().column(core::index<0>()).get(1).expect("the columns hold two rows")->value();
    }
};

struct GrowTextCase final {
    template <class End>
    using Owner = core::GrowTextOf<End>;
    static constexpr int live = 0;
    [[nodiscard]] static core::GrowText make(int value) noexcept {
        core::GrowText text = core::mint_grow_text(256);
        for (int count = 0; count < value; ++count)
            text.append(kAlloc, 'x').expect("the text has room");
        return text;
    }
    [[nodiscard]] static int read(auto const& owner) noexcept { return saturating_narrow<int>(owner.size()); }
};

struct HeapTextCase final {
    template <class End>
    using Owner = core::HeapTextOf<End>;
    static constexpr int live = 0;
    [[nodiscard]] static core::HeapText make(int value) noexcept { return core::freeze(GrowTextCase::make(value)); }
    [[nodiscard]] static int read(auto const& owner) noexcept { return saturating_narrow<int>(owner.view().size()); }
};

struct AlignedBytesCase final {
    template <class End>
    using Owner = ::foundation::AlignedBytes<64, End>;
    static constexpr int live = 0;
    [[nodiscard]] static ::foundation::AlignedBytes<64> make(int value) noexcept {
        return ::foundation::mint_aligned_bytes(kAlloc, ::foundation::alloc::BlockBytes<64>::constant<100>())
            .fill(saturating_narrow<std::uint8_t>(value));
    }
    [[nodiscard]] static int read(auto const& owner) noexcept {
        return *owner.view().get(99).expect("the block holds 100 bytes");
    }
};

struct AnyBytesCase final {
    template <class End>
    using Owner = ::foundation::AnyAlignedBytes<16, End>;
    static constexpr int live = 0;
    [[nodiscard]] static ::foundation::AnyAlignedBytes<16> make(int value) noexcept {
        return ::foundation::AnyAlignedBytes<16>{AlignedBytesCase::make(value)};
    }
    [[nodiscard]] static int read(auto const& owner) noexcept { return AlignedBytesCase::read(owner); }
};

struct TableCase final {
    template <class End>
    using Owner = ::foundation::SwissTableBuffer<std::uint64_t*, End>;
    static constexpr int live = 0;
    [[nodiscard]] static ::foundation::SwissTableBuffer<std::uint64_t*> make(int value) noexcept {
        auto buffer = ::foundation::SwissTableBuffer<std::uint64_t*>::allocate(kAlloc, 64);
        *buffer.ctrl().get(63).expect("the table holds 64 slots") = saturating_narrow<std::int8_t>(value);
        return buffer;
    }
    [[nodiscard]] static int read(auto const& owner) noexcept {
        return *owner.ctrl().get(63).expect("the table holds 64 slots");
    }
};

// A holder of one owner with one word, and a holder whose owner comes late.
template <class Case, class End>
struct HolderOf final {
    typename Case::template Owner<End> part;
};
template <class Case, class End>
struct LateHolderOf final {
    Option<typename Case::template Owner<End>> part{};
};

// The tag and the brand of a slot map that only the questions of the types name.
struct WordTag final {};
struct WordBrand final {};

// A class outside the base that takes the key.  Its move can run code of a caller, so no
// container trusts it, also through an Option.
struct KeptOutside {
    int value = 0;
    KeptOutside() noexcept = default;
    KeptOutside(KeptOutside&& from,
                core::WholeMove const& = core::whole_move_at(std::meta::access_context::current())) noexcept
        : value{from.value} {}
};
static_assert(core::MovesWithHolder<KeptOutside> && core::MoveRunsCode<KeptOutside>);
static_assert(core::MovesWithHolder<Option<KeptOutside>> && core::MoveRunsCode<Option<KeptOutside>>);

// The questions of the types, for one owner and one word.
template <class Case, core::StayingPlace End>
consteval void check_types() {
    using Kept = Case::template Owner<End>;
    using Other = Case::template Owner<std::conditional_t<std::is_same_v<End, WithHolder>, UntilReplaced, WithHolder>>;
    using Free = Case::template Owner<HandedOn>;
    constexpr bool can_be_replaced = std::is_same_v<End, UntilReplaced>;
    struct Holder {
        Kept part;
    };

    static_assert(sizeof(Kept) == sizeof(Free) && alignof(Kept) == alignof(Free));
    static_assert(core::MovesWithHolder<Kept> && !core::TakesWholeMove<Free>);
    static_assert(core::MovesWithHolder<Option<Kept>> && sizeof(Option<Kept>) == sizeof(Option<Free>));

    // No code moves the block out, and no owner that stays takes the block of another one.
    static_assert(!std::is_constructible_v<Free, Kept&&> && !std::is_assignable_v<Free&, Kept&&>);
    static_assert(!std::is_constructible_v<Other, Kept&&> && !std::is_assignable_v<Other&, Kept&&>);
    static_assert(!std::is_nothrow_move_constructible_v<Kept> && !std::is_copy_constructible_v<Kept>);
    static_assert(!std::is_assignable_v<Kept&, Kept&&> && !std::is_assignable_v<Kept&, Kept&>);

    // An owner of a function goes in at the build, and later only with UntilReplaced.
    static_assert(std::is_nothrow_constructible_v<Kept, Free&&> && !std::is_constructible_v<Kept, Free&>);
    static_assert(!std::is_constructible_v<Kept, Free const&&> && !std::is_assignable_v<Kept&, Free&>);
    static_assert(std::is_nothrow_assignable_v<Kept&, Free&&> == can_be_replaced);
    static_assert(std::is_assignable_v<Kept&, Free&&> == can_be_replaced);
    static_assert(std::is_assignable_v<Option<Kept>&, Option<Free>&&> == can_be_replaced);

    // The holder moves as a whole, and it goes to another thread when the free owner does.
    static_assert(std::is_nothrow_move_constructible_v<Holder> && !std::is_move_assignable_v<Holder>);
    static_assert(::foundation::transfer::Sendable<Kept> == ::foundation::transfer::Sendable<Free>);
    static_assert(::foundation::transfer::Sendable<Holder> == ::foundation::transfer::Sendable<Free>);
    static_assert(core::BareOwner<Kept> == core::BareOwner<Free>);
    static_assert(core::EndRunsCode<Kept> == core::EndRunsCode<Free>);

    // The move of a holder runs no more code than the one of a holder of the free owner, so
    // a container of the holder is no larger.
    static_assert(core::MoveRunsCode<HolderOf<Case, End>> == core::MoveRunsCode<HolderOf<Case, HandedOn>>);
    static_assert(core::MoveRunsCode<LateHolderOf<Case, End>> == core::MoveRunsCode<LateHolderOf<Case, HandedOn>>);
    static_assert(core::EndRunsCode<LateHolderOf<Case, End>> == core::EndRunsCode<LateHolderOf<Case, HandedOn>>);
    static_assert(sizeof(core::SlotMap<HolderOf<Case, End>, WordTag, WordBrand>)
                  == sizeof(core::SlotMap<HolderOf<Case, HandedOn>, WordTag, WordBrand>));
    static_assert(sizeof(core::SlotMap<LateHolderOf<Case, End>, WordTag, WordBrand>)
                  == sizeof(core::SlotMap<LateHolderOf<Case, HandedOn>, WordTag, WordBrand>));
}

// The value in an Option of an owner that stays.
template <class Case, class End>
[[nodiscard]] int read_option(Option<typename Case::template Owner<End>> const& held) noexcept {
    return held.match([](auto const& owner) noexcept { return Case::read(owner); }, []() noexcept { return -1; });
}

template <class Case, core::StayingPlace End>
void test_word() {
    check_types<Case, End>();
    int const before = live_objects;
    {
        HolderOf<Case, End> first{Case::make(5)};
        CRUCIBLE_FATAL_INVARIANT(Case::read(first.part) == 5 && live_objects == before + Case::live);
        HolderOf<Case, End> next{std::move(first)};
        CRUCIBLE_FATAL_INVARIANT(Case::read(next.part) == 5 && live_objects == before + Case::live);

        // The replacement ends the old block, from a temporary and from a named owner.
        if constexpr (std::is_same_v<End, UntilReplaced>) {
            next.part = Case::make(7);
            CRUCIBLE_FATAL_INVARIANT(Case::read(next.part) == 7 && live_objects == before + Case::live);
            auto named = Case::make(9);
            next.part = std::move(named);
            CRUCIBLE_FATAL_INVARIANT(Case::read(next.part) == 9 && live_objects == before + Case::live);
        }
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == before);
    {
        // An Option of the owner takes an owner of a function, and it moves with its holder.
        struct Late {
            Option<typename Case::template Owner<End>> part{};
        };
        Late first{};
        first.part.fill(Case::make(11));
        CRUCIBLE_FATAL_INVARIANT((read_option<Case, End>(first.part) == 11) && live_objects == before + Case::live);
        Late next{std::move(first)};
        CRUCIBLE_FATAL_INVARIANT((read_option<Case, End>(next.part) == 11) && live_objects == before + Case::live);
        if constexpr (std::is_same_v<End, UntilReplaced>) {
            next.part = Option<typename Case::template Owner<HandedOn>>::some(Case::make(13));
            CRUCIBLE_FATAL_INVARIANT((read_option<Case, End>(next.part) == 13) && live_objects == before + Case::live);
        }
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == before);
}

// The word of today keeps the free move, the assignment and the give of the owner.
template <class Case>
void test_handed_on() {
    using Free = Case::template Owner<HandedOn>;
    static_assert(std::is_nothrow_move_constructible_v<Free> && std::is_nothrow_move_assignable_v<Free>);
    static_assert(std::is_same_v<Free, decltype(Case::make(1))>);
    int const before = live_objects;
    {
        HolderOf<Case, HandedOn> holder{Case::make(5)};
        Free out{std::move(holder.part)};
        CRUCIBLE_FATAL_INVARIANT(Case::read(out) == 5 && live_objects == before + Case::live);
        holder.part = Case::make(6);
        CRUCIBLE_FATAL_INVARIANT(Case::read(holder.part) == 6 && live_objects == before + 2 * Case::live);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == before);
}

template <class... Cases>
void test_each_case() {
    ((test_word<Cases, WithHolder>(), test_word<Cases, UntilReplaced>(), test_handed_on<Cases>()), ...);
}

// A slot map of a member tag takes the word after its generation.  The tag names one
// member, so the map of each word has a holder of its own.
struct HandleTag final {};
using Capacity = core::Quantity<core::unit::Element, std::uint32_t>;
template <class End>
struct MapHolder final {
    struct[[= ::foundation::brand::arena_member_brand{}]] MapTag final {};
    core::SlotMap<Counted, HandleTag, MapTag, std::uint32_t, End> map =
        core::mint_member_slot_map<Counted, HandleTag, MapTag>(kAlloc, Capacity{4});
};

template <core::StayingPlace End>
void test_slot_map() {
    using Map = decltype(MapHolder<End>::map);
    static_assert(core::MovesWithHolder<Map> && std::is_nothrow_move_constructible_v<MapHolder<End>>);
    static_assert(!std::is_assignable_v<Map&, Map&&>);
    int const before = live_objects;
    {
        MapHolder<End> first{};
        auto const key = first.map.insert(Counted{21}).expect("the map has a free slot");
        MapHolder<End> next{std::move(first)};
        CRUCIBLE_FATAL_INVARIANT(next.map.get(key).expect("the key names the value")->value() == 21);
        CRUCIBLE_FATAL_INVARIANT(live_objects == before + 1);
        if constexpr (std::is_same_v<End, UntilReplaced>) {
            next.map =
                core::mint_member_slot_map<Counted, HandleTag, typename MapHolder<End>::MapTag>(kAlloc, Capacity{2});
            CRUCIBLE_FATAL_INVARIANT(next.map.is_empty() && live_objects == before);
            CRUCIBLE_FATAL_INVARIANT(next.map.get(key).is_none());
        }
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == before);
}

// An owner that stays writes through its own doors, and it copies into an owner of a
// function.
void test_doors_of_a_member() {
    struct Table {
        core::HeapArray<int, UntilReplaced> words;
        core::SegmentList<int, WithHolder> log{};
        core::GrowTextOf<WithHolder> line;
        core::HeapColumnsOf<WithHolder, int, char> rows;
    };
    Table table{.words = core::mint_heap_array(kAlloc, core::HeapCount<int>::constant<3>(), 4),
                .line = core::mint_grow_text(16),
                .rows = core::mint_heap_columns(
                    kAlloc, core::ElementCount{2}, [](std::size_t row) noexcept { return saturating_narrow<int>(row); },
                    [](std::size_t /*row*/) noexcept { return 'a'; })};
    table.words.set(1, 40);
    core::HeapArray<int> const copy = core::mint_heap_array_copy(kAlloc, table.words);
    CRUCIBLE_FATAL_INVARIANT(*copy.get(1).expect("the copy holds three elements") == 40);
    CRUCIBLE_FATAL_INVARIANT(table.log.try_append(kAlloc, 7).is_ok());
    table.log.append(kAlloc, 8);
    CRUCIBLE_FATAL_INVARIANT(table.log.size() == 2 && *table.log.last().expect("the list holds two elements") == 8);
    table.line.append(kAlloc, 'k').expect("the text has room");
    core::GrowText whole = core::mint_grow_text(16);
    whole.append(kAlloc, table.line).expect("the text has room");
    CRUCIBLE_FATAL_INVARIANT(whole.size() == 1);
    table.rows.set_row(1, 9, 'b');
    CRUCIBLE_FATAL_INVARIANT(core::with_rows(table.rows.view(), [](auto rows) noexcept { return rows.size(); }) == 2);
}

// An owner of a member that holds owners which stay: each inner owner ends with its block.
void test_owner_inside_of_an_owner() {
    struct Node {
        core::Box<Counted, WithHolder> leaf;
    };
    int const before = live_objects;
    {
        core::Box<Node, UntilReplaced> root{core::mint_box<Node>(kAlloc, core::mint_box<Counted>(kAlloc, 1))};
        CRUCIBLE_FATAL_INVARIANT(root->leaf->value() == 1 && live_objects == before + 1);
        root = core::mint_box<Node>(kAlloc, core::mint_box<Counted>(kAlloc, 2));
        CRUCIBLE_FATAL_INVARIANT(root->leaf->value() == 2 && live_objects == before + 1);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == before);
}

// A source inside of the object that the replacement ends: the block of the source lives on.
void test_replacement_from_inside() {
    struct Link {
        Counted value;
        Option<core::Box<Link>> next{};
    };
    int const before = live_objects;
    {
        core::Box<Link, UntilReplaced> head{core::mint_box<Link>(
            kAlloc, Counted{1}, Option<core::Box<Link>>::some(core::mint_box<Link>(kAlloc, Counted{2})))};
        CRUCIBLE_FATAL_INVARIANT(live_objects == before + 2);
        head = head->next.take().expect("the head has a next link");
        CRUCIBLE_FATAL_INVARIANT(head->value.value() == 2 && live_objects == before + 1);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == before);
}

// A masked array that comes late and takes writes after that: a class holds it, and the
// Option holds a Box of the class, whose frame lends the class.
void test_masked_array_that_comes_late() {
    struct Slots {
        core::MaskedArray<int, WithHolder> cells;
    };
    struct Table {
        Option<core::Box<Slots, WithHolder>> slots{};
    };
    Table table{};
    table.slots.fill(core::mint_box<Slots>(kAlloc, MaskedArrayCase::make(4)));
    table.slots.with_mut([](auto slots) noexcept { slots->cells.set_masked(7, 9); }, []() noexcept {});
    int const written = table.slots.match(
        [](core::Box<Slots, WithHolder> const& slots) noexcept { return MaskedArrayCase::read(slots->cells); },
        []() noexcept { return -1; });
    CRUCIBLE_FATAL_INVARIANT(written == 9);
}

}  // namespace

int main() {
    test_each_case<BoxCase, HeapArrayCase, AlignedArrayCase, MaskedArrayCase, SegmentListCase, SmallListCase<3>,
                   SmallListCase<9>, BitSetCase, ColumnsCase, GrowTextCase, HeapTextCase, AlignedBytesCase,
                   AnyBytesCase, TableCase>();
    test_slot_map<WithHolder>();
    test_slot_map<UntilReplaced>();
    test_doors_of_a_member();
    test_owner_inside_of_an_owner();
    test_replacement_from_inside();
    test_masked_array_that_comes_late();
    return 0;
}
