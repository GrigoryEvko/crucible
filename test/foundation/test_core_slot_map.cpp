// Tests of the SlotMap of foundation/core/SlotMap.h: insert, get, remove,
// the refusal of a stale or a forged key, the stack of the free slots, the
// retirement of a slot at its last generation, the walk in the order of
// the slots, the end of each value, and a property test against a model of
// the slots.  The property runs on fixy/check/Property.h, which shrinks a
// failure to a short sequence of steps.

#include <foundation/core/SlotMap.h>

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Convert.h>
#include <foundation/core/List.h>
#include <foundation/effects/Effect.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <fixy/os/Process.h>

#include "limited_child.h"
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
using ::foundation::core::FixedArray;
using ::foundation::core::FixedList;
using ::foundation::core::Index;
using ::foundation::core::mint_slot_map;
using ::foundation::core::Quantity;
namespace unit = ::foundation::core::unit;

struct HandleTag final {};

using Capacity = Quantity<unit::Element, std::uint32_t>;

// The allocation capability of each mint of the test.  Each test mints its
// map in its own body, so the fresh brand of the map stays in that body.
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The index and the generation of a key.
template <class Key>
[[nodiscard]] std::uint32_t index_of(Key key) noexcept {
    return static_cast<std::uint32_t>(key.word().raw());
}
template <class Key>
[[nodiscard]] std::uint64_t generation_of(Key key) noexcept {
    return key.word().raw() >> 32;
}

void test_insert_get_remove() {
    auto map = mint_slot_map<int, HandleTag>(kAlloc, Capacity{4});
    using Key = decltype(map)::key_type;
    CRUCIBLE_FATAL_INVARIANT(map.is_empty() && map.size() == 0 && map.capacity().raw() == 4);
    Key const first = map.insert(10).expect("the map has a free slot");
    Key const second = map.insert(20).expect("the map has a free slot");
    Key const third = map.insert(30).expect("the map has a free slot");
    CRUCIBLE_FATAL_INVARIANT(index_of(first) == 0 && index_of(second) == 1 && index_of(third) == 2);
    CRUCIBLE_FATAL_INVARIANT(generation_of(first) == 1 && map.size() == 3);
    CRUCIBLE_FATAL_INVARIANT(*map.get(second).expect("the key is live") == 20);
    *map.get(second).expect("the key is live") = 21;
    CRUCIBLE_FATAL_INVARIANT(map.remove(second).expect("the key is live") == 21);
    CRUCIBLE_FATAL_INVARIANT(map.get(second).is_none() && map.remove(second).is_none() && map.size() == 2);
    // The freed slot is on the top of the stack, so the next insert takes it
    // with a new generation, and the stale key stays refused.
    Key const reused = map.insert(40).expect("the map has a free slot");
    CRUCIBLE_FATAL_INVARIANT(index_of(reused) == 1 && generation_of(reused) == 3);
    CRUCIBLE_FATAL_INVARIANT(map.get(second).is_none() && *map.get(reused).expect("the key is live") == 40);
    decltype(map) const& view = map;
    CRUCIBLE_FATAL_INVARIANT(*view.get(third).expect("the key is live") == 30);
}

// An insert into a full map gives Full, and a linear value comes back in it.
void test_full_map() {
    auto map = mint_slot_map<int, HandleTag>(kAlloc, Capacity{2});
    static_cast<void>(map.insert(1).expect("the map has a free slot"));
    static_cast<void>(map.insert(2).expect("the map has a free slot"));
    CRUCIBLE_FATAL_INVARIANT(map.insert(3).is_err() && map.size() == 2);
    decltype(map) empty{};
    CRUCIBLE_FATAL_INVARIANT(empty.insert(1).is_err() && empty.capacity().raw() == 0);
    auto none = mint_slot_map<int, HandleTag>(kAlloc, Capacity{0});
    CRUCIBLE_FATAL_INVARIANT(none.insert(1).is_err() && none.is_empty());
}

// A linear value.  The seal makes its assignment user-provided, so it is not
// trivially copyable.
struct[[= ::foundation::linear::linear{}]] Token final {
    int id = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    explicit Token(int from) noexcept : id{from} {}
    Token(Token&& other) noexcept : id{other.id} {}
    Token& operator=(Token&& other) noexcept {
        id = other.id;
        return *this;
    }
    Token(Token const&) = delete;
};

void test_linear_values() {
    auto map = mint_slot_map<Token, HandleTag>(kAlloc, Capacity{1});
    auto const key = map.insert(Token{1}).expect("the map has a free slot");
    auto refused = map.insert(Token{2});
    CRUCIBLE_FATAL_INVARIANT(refused.is_err());
    Token back = std::move(refused).err().expect("the map is full").take();
    CRUCIBLE_FATAL_INVARIANT(back.id == 2);
    ::foundation::linear::drop(std::move(back));
    Token first = map.remove(key).expect("the key is live");
    CRUCIBLE_FATAL_INVARIANT(first.id == 1 && map.is_empty());
    ::foundation::linear::drop(std::move(first));
    std::move(map).expect_empty("the test took each token out of the map");
}

// A table whose values hold the key of their own slot.  A value names its key
// type, so the map takes a member tag, which a value can name.
struct KeyedTable {
    struct[[= ::foundation::brand::arena_member_brand{}]] MapTag final {};
    using Key = ::foundation::core::SlotKey<HandleTag, MapTag>;
    struct Value final {
        Key own;
        int payload = 0;
    };
    ::foundation::core::SlotMap<Value, HandleTag, MapTag> map =
        ::foundation::core::mint_member_slot_map<Value, HandleTag, MapTag>(kAlloc, Capacity{2});
};

// An owner of two member maps that hands its note to the mint of each one.
struct NotedTables {
    struct[[= ::foundation::brand::arena_member_brand{}]] FirstTag final {};
    struct[[= ::foundation::brand::arena_member_brand{}]] SecondTag final {};
    ::foundation::core::TakeNote note{};
    ::foundation::core::SlotMap<int, HandleTag, FirstTag> first;
    ::foundation::core::SlotMap<int, HandleTag, SecondTag> second;

    NotedTables(Capacity of_first, Capacity of_second) noexcept
        : first{::foundation::core::mint_member_slot_map<int, HandleTag, FirstTag>(kAlloc, of_first, note)},
          second{::foundation::core::mint_member_slot_map<int, HandleTag, SecondTag>(kAlloc, of_second, note)} {}
};

// A map whose storage the host refuses is empty and takes no value, and the note holds the reason.  A take that works
// leaves the note as it is.  After a refusal, the mint of the next map takes nothing, also when the host has room for it.
void test_member_mint_with_a_note(::fixy::TestRunnerCtx const& test) {
    NotedTables whole{Capacity{2}, Capacity{0}};
    CRUCIBLE_FATAL_INVARIANT(whole.note.refusal().is_none());
    CRUCIBLE_FATAL_INVARIANT(whole.first.insert(7).is_ok() && whole.second.insert(7).is_err());
    ::crucible::test::require_clean_exit(
        test, ::crucible::test::run_under_limit(test, [&test] noexcept {
            // The largest count of slots takes more than two times the margin of the limit.
            NotedTables refused{Capacity{~std::uint32_t{0}}, Capacity{2}};
            CRUCIBLE_TEST_ASSERT(
                test, refused.note.refusal().is_some_and([](::foundation::alloc::AllocError reason) noexcept {
                    return reason == ::foundation::alloc::AllocError::out_of_memory;
                }));
            CRUCIBLE_TEST_ASSERT(test, refused.first.insert(7).is_err() && refused.second.insert(7).is_err());
        }));
}

// The build of a value of the payload for the key of its slot.
[[nodiscard]] auto build_keyed(int payload) noexcept {
    return [payload](KeyedTable::Key key) noexcept { return KeyedTable::Value{.own = key, .payload = payload}; };
}

// insert_with_key gives the build the key that the door gives back, so the
// value holds its own key, and get of that key finds the value.  The build of a
// full map does not run, and the door gives NoFreeSlot.  A slot that a remove
// freed gives the next build a key of a new generation.
void test_insert_with_key() {
    using Key = KeyedTable::Key;
    KeyedTable table{};
    Key const first = table.map.insert_with_key(build_keyed(10)).expect("the map has a free slot");
    Key const second = table.map.insert_with_key(build_keyed(20)).expect("the map has a free slot");
    CRUCIBLE_FATAL_INVARIANT(index_of(first) == 0 && index_of(second) == 1 && generation_of(first) == 1);
    CRUCIBLE_FATAL_INVARIANT(table.map.get(first).expect("the key is live")->own == first);
    CRUCIBLE_FATAL_INVARIANT(table.map.get(second).expect("the key is live")->payload == 20);
    int builds = 0;
    auto const refused = table.map.insert_with_key([&builds](Key key) noexcept {
        ++builds;
        return KeyedTable::Value{.own = key, .payload = 30};
    });
    CRUCIBLE_FATAL_INVARIANT(builds == 0 && table.map.size() == 2);
    CRUCIBLE_FATAL_INVARIANT(refused.is_err_and([](::foundation::core::NoFreeSlot why) noexcept {
        return why == ::foundation::core::NoFreeSlot::each_slot_holds_a_value;
    }));
    static_cast<void>(table.map.remove(first).expect("the key is live"));
    Key const reused = table.map.insert_with_key(build_keyed(40)).expect("the remove freed a slot");
    CRUCIBLE_FATAL_INVARIANT(index_of(reused) == 0 && generation_of(reused) == 3 && !(reused == first));
    CRUCIBLE_FATAL_INVARIANT(table.map.get(first).is_none());
    CRUCIBLE_FATAL_INVARIANT(table.map.get(reused).expect("the key is live")->own == reused);
}

// insert_with_key puts a linear value in place, and a full map runs no build,
// so no linear value is lost.
void test_insert_with_key_of_a_linear_value() {
    auto map = mint_slot_map<Token, HandleTag>(kAlloc, Capacity{1});
    using MapKey = decltype(map)::key_type;
    MapKey const key =
        map.insert_with_key([](MapKey /*key*/) noexcept { return Token{5}; }).expect("the map has a free slot");
    CRUCIBLE_FATAL_INVARIANT(map.insert_with_key([](MapKey /*key*/) noexcept { return Token{6}; }).is_err()
                             && map.size() == 1);
    Token kept = map.remove(key).expect("the key is live");
    CRUCIBLE_FATAL_INVARIANT(kept.id == 5);
    ::foundation::linear::drop(std::move(kept));
    std::move(map).expect_empty("the test took the token out of the map");
}

// A word from outside is a claim, and admit checks it: an index past the used
// slots, an even generation, the word of a removed value, a generation past
// the word of the generation, and the empty value of an Option are each
// refused.  A key that goes out as a word and comes back through admit is the
// same key, and it finds its value.
void test_admitted_words() {
    auto map = mint_slot_map<int, HandleTag, std::uint8_t>(kAlloc, Capacity{8});
    using Key = decltype(map)::key_type;
    using Word = Key::word_type;
    Key const live = map.insert(7).expect("the map has a free slot");
    Key const removed = map.insert(8).expect("the map has a free slot");
    static_cast<void>(map.remove(removed).expect("the key is live"));
    Key const back = map.admit(live.word()).expect("the word of a live key names its value");
    CRUCIBLE_FATAL_INVARIANT(back == live && *map.get(back).expect("the key is live") == 7);
    CRUCIBLE_FATAL_INVARIANT(map.admit(Word{(std::uint64_t{1} << 32) | 5u}).is_none());
    CRUCIBLE_FATAL_INVARIANT(map.admit(Word{std::uint64_t{2} << 32}).is_none());
    CRUCIBLE_FATAL_INVARIANT(map.admit(Word{std::uint64_t{2} << 32 | 1u}).is_none());
    CRUCIBLE_FATAL_INVARIANT(map.admit(removed.word()).is_none());
    CRUCIBLE_FATAL_INVARIANT(map.admit(Word{live.word().raw() + (std::uint64_t{256} << 32)}).is_none());
    CRUCIBLE_FATAL_INVARIANT(map.admit(Word{~std::uint64_t{0}}).is_none() && map.admit(Word{0}).is_none());
    CRUCIBLE_FATAL_INVARIANT(map.size() == 1);
    // A map with no slots admits no word.
    decltype(map) const empty{};
    CRUCIBLE_FATAL_INVARIANT(empty.admit(live.word()).is_none() && empty.admit(Word{0}).is_none());
}

// With a generation of 8 bits a slot takes 127 values, and the remove of the
// last one retires the slot: no later insert takes it, and no key of it finds
// a value again.  The last value has the generation 253, and the retired slot
// holds the generation 254.  admit refuses the word of that generation, the
// word of the largest generation and the words of the first generations.
void test_last_generation_retires_the_slot() {
    auto map = mint_slot_map<int, HandleTag, std::uint8_t>(kAlloc, Capacity{2});
    using Key = decltype(map)::key_type;
    FixedList<Key, 127> keys;
    for (int turn = 0; turn < 127; ++turn) {
        Key const key = map.insert(turn).expect("the map has a free slot");
        CRUCIBLE_FATAL_INVARIANT(index_of(key) == 0 && generation_of(key) == static_cast<std::uint64_t>(2 * turn + 1));
        static_cast<void>(keys.append(key).expect("the list holds 127 keys"));
        CRUCIBLE_FATAL_INVARIANT(map.remove(key).expect("the key is live") == turn);
    }
    Key const next = map.insert(500).expect("the second slot is free");
    CRUCIBLE_FATAL_INVARIANT(index_of(next) == 1 && generation_of(next) == 1);
    CRUCIBLE_FATAL_INVARIANT(map.insert(501).is_err() && map.size() == 1);
    for (Key const key : keys) {
        CRUCIBLE_FATAL_INVARIANT(map.get(key).is_none());
    }
    using Word = Key::word_type;
    CRUCIBLE_FATAL_INVARIANT(map.admit(Word{0}).is_none() && map.admit(Word{std::uint64_t{1} << 32}).is_none());
    CRUCIBLE_FATAL_INVARIANT(map.admit(Word{std::uint64_t{254} << 32}).is_none()
                             && map.admit(Word{std::uint64_t{255} << 32}).is_none()
                             && map.admit(Word{std::uint64_t{253} << 32}).is_none());
    static_cast<void>(map.remove(next).expect("the key is live"));
    Key const again = map.insert(502).expect("the second slot is free again");
    CRUCIBLE_FATAL_INVARIANT(index_of(again) == 1 && generation_of(again) == 3);
}

// True when the generation of key is a live generation of a word of 8 bits:
// an odd word below the largest word.
template <class Key>
[[nodiscard]] bool has_live_generation(Key key) noexcept {
    return (generation_of(key) & 1u) == 1u && generation_of(key) < 255;
}

// Each door that gives a key gives it a live generation: insert, the walk of
// keys() and admit.  The constructor of a key takes a LiveGeneration, so the
// type holds this fact, and this test reads it at each door.  The map has a
// generation of 8 bits, so the test gets to each state of a slot.  The first
// slot retired and holds the retired generation 254.  The second slot holds a
// value with the generation 3.  The third slot is free with the generation 2.
// No value took the fourth slot.  The check file of the header pins the
// generation of the empty value of an Option of a key, which is no live
// generation.
void test_each_key_has_a_live_generation() {
    auto map = mint_slot_map<int, HandleTag, std::uint8_t>(kAlloc, Capacity{4});
    using Key = decltype(map)::key_type;
    using Word = Key::word_type;
    for (int turn = 0; turn < 127; ++turn) {
        Key const key = map.insert(turn).expect("the first slot is free");
        CRUCIBLE_FATAL_INVARIANT(index_of(key) == 0 && has_live_generation(key));
        static_cast<void>(map.remove(key).expect("the key is live"));
    }
    Key const early = map.insert(1).expect("the second slot is free");
    CRUCIBLE_FATAL_INVARIANT(index_of(early) == 1 && has_live_generation(early));
    static_cast<void>(map.remove(early).expect("the key is live"));
    Key const live = map.insert(2).expect("the second slot is free again");
    CRUCIBLE_FATAL_INVARIANT(index_of(live) == 1 && generation_of(live) == 3);
    Key const freed = map.insert(3).expect("the third slot is free");
    CRUCIBLE_FATAL_INVARIANT(index_of(freed) == 2 && has_live_generation(freed));
    static_cast<void>(map.remove(freed).expect("the key is live"));
    // The walk passes the retired slot and the free slot.
    std::size_t walked = 0;
    map.for_each_key([&walked, live](Key const key) noexcept {
        CRUCIBLE_FATAL_INVARIANT(has_live_generation(key) && key == live);
        ++walked;
    });
    CRUCIBLE_FATAL_INVARIANT(walked == 1);
    // admit takes each word of the four indexes and of each generation of 8
    // bits and of one more bit.  It gives a key only for the word of the live
    // value: not for the generation 254 of the retired slot, and not for the
    // even generation of the free slot.
    std::size_t admitted = 0;
    for (std::uint64_t index = 0; index < 4; ++index) {
        for (std::uint64_t generation = 0; generation < 512; ++generation) {
            for (Key const key : map.admit(Word{(generation << 32) | index})) {
                CRUCIBLE_FATAL_INVARIANT(has_live_generation(key) && key == live);
                ++admitted;
            }
        }
    }
    CRUCIBLE_FATAL_INVARIANT(admitted == 1 && map.size() == 1);
}

// for_each_value gives each value, and for_each_key each key, in the order of
// the slots, and both pass the free slots.  A body of a walk does not reach
// the map, so the test collects the keys and reads the map after the walk.
void test_walk_in_slot_order() {
    auto map = mint_slot_map<int, HandleTag>(kAlloc, Capacity{8});
    using Key = decltype(map)::key_type;
    Key const first = map.insert(0).expect("the map has a free slot");
    static_cast<void>(map.insert(10).expect("the map has a free slot"));
    static_cast<void>(map.insert(20).expect("the map has a free slot"));
    Key const fourth = map.insert(30).expect("the map has a free slot");
    static_cast<void>(map.insert(40).expect("the map has a free slot"));
    Key const sixth = map.insert(50).expect("the map has a free slot");
    static_cast<void>(map.remove(first).expect("the key is live"));
    static_cast<void>(map.remove(fourth).expect("the key is live"));
    int expected_sum = 0;
    int last = -1;
    map.for_each_value([&last, &expected_sum](int const value) noexcept {
        CRUCIBLE_FATAL_INVARIANT(value > last);
        last = value;
        expected_sum += value;
    });
    CRUCIBLE_FATAL_INVARIANT(expected_sum == 10 + 20 + 40 + 50);
    FixedList<Key, 8> walked;
    map.for_each_key([&walked](Key const key) noexcept {
        static_cast<void>(walked.append(key).expect("the list holds each key of the map"));
    });
    std::uint32_t last_index = 0;
    std::size_t read = 0;
    for (Key const key : std::as_const(walked)) {
        CRUCIBLE_FATAL_INVARIANT(read == 0 || index_of(key) > last_index);
        last_index = index_of(key);
        CRUCIBLE_FATAL_INVARIANT(map.get(key).is_some());
        ++read;
    }
    CRUCIBLE_FATAL_INVARIANT(read == 4 && last_index == 5);
    map.for_each_value([](int& value) noexcept { value += 1; });
    CRUCIBLE_FATAL_INVARIANT(*map.get(sixth).expect("the key is live") == 51);
    decltype(map) const& view = map;
    int const_sum = 0;
    view.for_each_value([&const_sum](int const& value) noexcept { const_sum += value; });
    CRUCIBLE_FATAL_INVARIANT(const_sum == 11 + 21 + 41 + 51);
    decltype(map) const empty{};
    empty.for_each_value([](int const& value) noexcept {
        static_cast<void>(value);
        ::foundation::core::fatal("an empty map gives no value to a walk");
    });
    empty.for_each_key([](Key const key) noexcept {
        static_cast<void>(key);
        ::foundation::core::fatal("an empty map gives no key to a walk");
    });
}

// A cursor of the keys that a caller kept past a remove of its slot gave a key
// with the even generation of the free slot.  get with that key gave a Ref of
// the dead value, and remove with it stored a live generation on the empty
// slot, ended the dead value and put the index on the free stack a second
// time, so two inserts took one slot.  The walk of the keys is a body door,
// and its gate refuses a body that changes the map.  So the child takes the
// key from the walk, and runs the steps of that shape after the walk: the
// remove of the value of the key, and a get, a second remove and two inserts
// with the same key.  The child ends with the exit code 0 only when the map
// stays whole: the key has a live generation, the stale key finds no value,
// the size stays right, and the two inserts take two slots.
void test_key_of_a_walk_after_the_remove_of_its_value(::fixy::TestRunnerCtx const& test) {
    ::fixy::process::Child child =
        ::fixy::process::spawn_child(test, [] noexcept {
            auto map = mint_slot_map<std::uint64_t, HandleTag>(kAlloc, Capacity{4});
            using Key = decltype(map)::key_type;
            Key const first = map.insert(0x5EED).expect("the map has a free slot");
            ::foundation::core::Option<Key> walked{};
            std::size_t count = 0;
            map.for_each_key([&walked, &count](Key const key) noexcept {
                walked = ::foundation::core::Option<Key>::some(key);
                ++count;
            });
            Key const kept = std::move(walked).expect("the walk gives the key of the value");
            CRUCIBLE_FATAL_INVARIANT(count == 1 && kept == first && (generation_of(kept) & 1u) == 1u);
            CRUCIBLE_FATAL_INVARIANT(map.remove(first).expect("the key is live") == 0x5EED);
            CRUCIBLE_FATAL_INVARIANT(map.get(kept).is_none() && map.remove(kept).is_none() && map.size() == 0);
            Key const second = map.insert(1).expect("the map has a free slot");
            Key const third = map.insert(2).expect("the map has a free slot");
            CRUCIBLE_FATAL_INVARIANT(index_of(second) != index_of(third) && map.size() == 2);
            CRUCIBLE_FATAL_INVARIANT((generation_of(second) & 1u) == 1u && (generation_of(third) & 1u) == 1u);
            CRUCIBLE_FATAL_INVARIANT(*map.get(second).expect("the key is live") == 1
                                     && *map.get(third).expect("the key is live") == 2);
        }).expect("the test starts a child");
    ::fixy::process::ChildReport const report = ::fixy::process::wait(std::move(child)).expect("the child ends");
    CRUCIBLE_FATAL_INVARIANT(report.is_exit_with(0));
}

// The slots never move, so a Ref of get names its value across each later
// insert.  The ASan run finds a read of freed storage if an insert moved them.
void test_ref_survives_inserts() {
    auto map = mint_slot_map<std::uint64_t, HandleTag>(kAlloc, Capacity{512});
    auto const first = map.insert(77u).expect("the map has a free slot");
    auto const held = map.get(first).expect("the key is live");
    for (std::uint64_t value = 0; value < 511; ++value) {
        static_cast<void>(map.insert(value).expect("the map has a free slot"));
    }
    CRUCIBLE_FATAL_INVARIANT(*held == 77u && map.size() == 512);
}

// A value of a line of the cache.  Its map takes storage from the allocator
// of an alignment past 16, which takes a count of bytes that is a multiple of
// the alignment, so the ASan run refuses a count that is not.
struct alignas(64) Line final {
    std::uint64_t value = 0;
};

// Each slot of a map of an over-aligned value lies at the alignment of the
// value, and the values keep their contents.
void test_over_aligned_values() {
    auto map = mint_slot_map<Line, HandleTag>(kAlloc, Capacity{3});
    using Key = decltype(map)::key_type;
    Key const first = map.insert(Line{11}).expect("the map has a free slot");
    Key const second = map.insert(Line{22}).expect("the map has a free slot");
    Key const third = map.insert(Line{33}).expect("the map has a free slot");
    auto const held = map.get(second).expect("the key is live");
    CRUCIBLE_FATAL_INVARIANT(::foundation::core::address_of(held).is_aligned<64>());
    CRUCIBLE_FATAL_INVARIANT((*held).value == 22 && map.remove(first).expect("the key is live").value == 11);
    CRUCIBLE_FATAL_INVARIANT((*map.get(third).expect("the key is live")).value == 33 && map.size() == 2);
}

// A value that writes its label into a log at its end.  The brand of the Ref
// of the log is a template argument, so no fresh brand leaves its scope.
template <class LogRef>
struct Logged final {
    LogRef log;
    int label = 0;
    bool is_live = true;
    Logged(LogRef target, int from) noexcept : log{target}, label{from} {}
    Logged(Logged&& other) noexcept : log{other.log}, label{other.label} { other.is_live = false; }
    Logged(Logged const&) = delete;
    Logged& operator=(Logged&&) = delete;
    Logged& operator=(Logged const&) = delete;
    ~Logged() {
        if (is_live) {
            static_cast<void>((*log).append(label).expect("the log has room"));
        }
    }
};

// Each value ends exactly one time: at its remove, or at the end of the map
// in the order of the slots.
void test_each_value_ends_once_in_slot_order() {
    FixedList<int, 16> log;
    auto const log_ref = ::foundation::core::to(log);
    using Value = Logged<std::remove_const_t<decltype(log_ref)>>;
    {
        auto map = mint_slot_map<Value, HandleTag>(kAlloc, Capacity{8});
        static_cast<void>(map.insert(Value{log_ref, 0}).expect("the map has a free slot"));
        auto const second = map.insert(Value{log_ref, 1}).expect("the map has a free slot");
        static_cast<void>(map.insert(Value{log_ref, 2}).expect("the map has a free slot"));
        static_cast<void>(map.insert(Value{log_ref, 3}).expect("the map has a free slot"));
        {
            Value const taken = map.remove(second).expect("the key is live");
            CRUCIBLE_FATAL_INVARIANT(taken.label == 1 && log.size() == 0);
        }
        CRUCIBLE_FATAL_INVARIANT(log.size() == 1);
        static_cast<void>(map.insert(Value{log_ref, 9}).expect("the map has a free slot"));
    }
    FixedArray<int, 5> const expected{1, 0, 9, 2, 3};
    CRUCIBLE_FATAL_INVARIANT(::foundation::core::equal(log.view(), expected.view()));
}

// A move gives the slots to the target and leaves the source empty.
void test_moves() {
    auto source = mint_slot_map<int, HandleTag>(kAlloc, Capacity{4});
    auto const key = source.insert(5).expect("the map has a free slot");
    decltype(source) target{std::move(source)};
    CRUCIBLE_FATAL_INVARIANT(*target.get(key).expect("the key is live") == 5 && target.capacity().raw() == 4);
    decltype(source) other{};
    other = std::move(target);
    CRUCIBLE_FATAL_INVARIANT(*other.get(key).expect("the key is live") == 5 && other.size() == 1);
}

// A class that holds its map as a member names a member tag, which it nests
// beside the member, and the map takes the tag as its brand.  The class names
// the key type with the tag.
struct HandleTable {
    struct[[= ::foundation::brand::arena_member_brand{}]] MapTag final {};
    using Key = ::foundation::core::SlotKey<HandleTag, MapTag>;
    ::foundation::core::SlotMap<int, HandleTag, MapTag> map =
        ::foundation::core::mint_member_slot_map<int, HandleTag, MapTag>(kAlloc, Capacity{4});
};

// The map of a member keeps its keys and its values as a minted map does.
// Two objects of the class share the brand (the residual of a member brand),
// so a move gives the slots of one holder to the other, and the keys follow
// the slots.  The probe of the owners reads the moved-from map.
void test_member_map() {
    HandleTable first{};
    HandleTable::Key const key = first.map.insert(5).expect("the map has a free slot");
    CRUCIBLE_FATAL_INVARIANT(*first.map.get(key).expect("the key is live") == 5 && first.map.capacity().raw() == 4);
    HandleTable second{};
    second.map = std::move(first.map);
    CRUCIBLE_FATAL_INVARIANT(*second.map.get(key).expect("the key is live") == 5 && second.map.size() == 1);
    CRUCIBLE_FATAL_INVARIANT(second.map.remove(key).expect("the key is live") == 5 && second.map.is_empty());
}

// Two objects of a class share the member tag of their maps, so a key of the
// map of one object compiles against the map of the second object.  The key
// holds the identity of its map, so the second map gives no value for it and
// keeps its own value.  Each slot of the two maps has the same index and the
// same generation.
void test_key_of_second_object_of_member_map() {
    HandleTable first{};
    HandleTable second{};
    HandleTable::Key const key = first.map.insert(5).expect("the map has a free slot");
    HandleTable::Key const other = second.map.insert(6).expect("the map has a free slot");
    CRUCIBLE_FATAL_INVARIANT(second.map.get(key).is_none());
    CRUCIBLE_FATAL_INVARIANT(second.map.remove(key).is_none() && second.map.size() == 1);
    decltype(second.map) const& view = second.map;
    CRUCIBLE_FATAL_INVARIANT(view.get(key).is_none() && first.map.get(other).is_none());
    CRUCIBLE_FATAL_INVARIANT(*first.map.get(key).expect("the key is live") == 5);
    CRUCIBLE_FATAL_INVARIANT(*second.map.get(other).expect("the key is live") == 6);
}

// The run of the recursion that holds a map, and what the inner run read with
// the key of the outer run.
enum class Run : std::uint8_t {
    Outer,
    Inner
};
enum class OuterKeyRead : std::uint8_t {
    HadNoKeyOfTheMap,
    GaveNoValue,
    GaveValue
};
struct NoKey final {};

// The outer run is one instance of this function template, and the inner run
// is a second one, with the key of the outer map as its argument.  The inner
// run has the key type of the outer map: the result HadNoKeyOfTheMap tells
// when it does not.  The two runs then hold two live maps of one type, and the
// key of the outer map compiles against the inner map.  Each of the two maps
// holds one value in its first slot, with one index and one generation.
[[nodiscard]] OuterKeyRead read_inner_map_with_outer_key(Run run, auto outer) {
    auto map = mint_slot_map<int, HandleTag>(kAlloc, Capacity{4});
    using Key = decltype(map)::key_type;
    Key const key = map.insert(run == Run::Outer ? 100 : 101).expect("the map has a free slot");
    if (run == Run::Outer) {
        return read_inner_map_with_outer_key(Run::Inner, key);
    }
    if constexpr (std::is_same_v<decltype(outer), Key>) {
        bool const is_refused = map.get(outer).is_none() && map.remove(outer).is_none() && !(outer == key);
        if (!is_refused) {
            return OuterKeyRead::GaveValue;
        }
        CRUCIBLE_FATAL_INVARIANT(map.size() == 1 && *map.get(key).expect("the key is live") == 101);
        return OuterKeyRead::GaveNoValue;
    } else {
        return OuterKeyRead::HadNoKeyOfTheMap;
    }
}

// Two live maps of one site brand: the inner map gives no value for the key
// of the outer map.
void test_key_of_second_map_of_one_site() {
    CRUCIBLE_FATAL_INVARIANT(read_inner_map_with_outer_key(Run::Outer, NoKey{}) == OuterKeyRead::GaveNoValue);
}

// A key of slots that ended is stale.  The member of the first object takes
// the slots of the second object, and its own slots end.  The member then
// gives no value for a key of the ended slots, also when the slot of that
// index holds a value of the same generation.
void test_stale_key_of_ended_slots() {
    HandleTable first{};
    HandleTable second{};
    HandleTable::Key const stale = first.map.insert(5).expect("the map has a free slot");
    HandleTable::Key const live = second.map.insert(6).expect("the map has a free slot");
    first.map = std::move(second.map);
    CRUCIBLE_FATAL_INVARIANT(first.map.get(stale).is_none());
    CRUCIBLE_FATAL_INVARIANT(first.map.remove(stale).is_none() && first.map.size() == 1);
    CRUCIBLE_FATAL_INVARIANT(*first.map.get(live).expect("the key is live") == 6);
}

// A class with a map of a member tag and the capacity of its constructor, so
// two objects hold maps of one type with different counts of slots.  The
// generation is one byte, so a slot retires after 127 values.
struct SizedTable {
    struct[[= ::foundation::brand::arena_member_brand{}]] MapTag final {};
    using Key = ::foundation::core::SlotKey<HandleTag, MapTag>;
    ::foundation::core::SlotMap<int, HandleTag, MapTag, std::uint8_t> map;
    explicit SizedTable(Capacity capacity) noexcept
        : map{::foundation::core::mint_member_slot_map<int, HandleTag, MapTag, std::uint8_t>(kAlloc, capacity)} {}
};

// get and remove read a key as a fact of its map: they do not test the low
// bit of its generation.  Each case in which the slot of a key holds no value
// of the key: the slot is free after the remove of the value, the slot holds
// the next value, the slot retired, the map took the slots of a second map,
// and the slots went to a second holder.
void test_keys_after_each_change_of_their_slots() {
    using Key = SizedTable::Key;
    SizedTable first{Capacity{8}};
    SizedTable second{Capacity{1}};
    Key const removed = first.map.insert(10).expect("the map has a free slot");
    static_cast<void>(first.map.insert(11).expect("the map has a free slot"));
    static_cast<void>(first.map.insert(12).expect("the map has a free slot"));
    static_cast<void>(first.map.insert(13).expect("the map has a free slot"));
    static_cast<void>(first.map.insert(14).expect("the map has a free slot"));
    Key const high = first.map.insert(15).expect("the map has a free slot");
    Key const small = second.map.insert(20).expect("the map has a free slot");
    CRUCIBLE_FATAL_INVARIANT(index_of(high) == 5 && index_of(small) == 0);

    // The slot of the key is free, with an even generation.
    CRUCIBLE_FATAL_INVARIANT(first.map.remove(removed).expect("the key is live") == 10);
    CRUCIBLE_FATAL_INVARIANT(first.map.get(removed).is_none() && first.map.remove(removed).is_none());
    // The slot holds the next value, with the next odd generation.
    Key const reused = first.map.insert(16).expect("the map has a free slot");
    CRUCIBLE_FATAL_INVARIANT(index_of(reused) == 0 && generation_of(reused) == 3);
    CRUCIBLE_FATAL_INVARIANT(first.map.get(removed).is_none() && first.map.remove(removed).is_none());
    CRUCIBLE_FATAL_INVARIANT(*first.map.get(reused).expect("the key is live") == 16 && first.map.size() == 6);

    // The slot retires at the end of its largest live generation, 253, with
    // the retired generation 254.  No key of the slot finds a value, and the
    // first key of the slot has the generation 1 again in no later value.
    Key last = reused;
    for (int turn = 0; turn < 125; ++turn) {
        static_cast<void>(first.map.remove(last).expect("the key is live"));
        last = first.map.insert(100 + turn).expect("the map has a free slot");
        CRUCIBLE_FATAL_INVARIANT(index_of(last) == 0);
    }
    CRUCIBLE_FATAL_INVARIANT(generation_of(last) == 253);
    static_cast<void>(first.map.remove(last).expect("the key is live"));
    CRUCIBLE_FATAL_INVARIANT(first.map.get(last).is_none() && first.map.get(removed).is_none());
    CRUCIBLE_FATAL_INVARIANT(first.map.get(reused).is_none() && first.map.remove(last).is_none());
    Key const fresh = first.map.insert(17).expect("the map has a free slot");
    CRUCIBLE_FATAL_INVARIANT(index_of(fresh) == 6 && first.map.get(removed).is_none() && first.map.size() == 6);

    // A key of a map with six used slots on a map of one slot.
    CRUCIBLE_FATAL_INVARIANT(second.map.get(high).is_none() && second.map.remove(high).is_none());
    CRUCIBLE_FATAL_INVARIANT(second.map.get(fresh).is_none() && first.map.get(small).is_none());

    // The slots go to a second holder with their identity, and each key
    // follows its slots: a live key finds its value there, and a stale key
    // finds none.
    SizedTable third{Capacity{0}};
    CRUCIBLE_FATAL_INVARIANT(third.map.get(high).is_none() && third.map.remove(high).is_none());
    third.map = std::move(first.map);
    CRUCIBLE_FATAL_INVARIANT(*third.map.get(high).expect("the key is live") == 15 && third.map.size() == 6);
    CRUCIBLE_FATAL_INVARIANT(third.map.get(removed).is_none() && third.map.get(last).is_none());
    CRUCIBLE_FATAL_INVARIANT(third.map.remove(fresh).expect("the key is live") == 17);
    CRUCIBLE_FATAL_INVARIANT(third.map.get(fresh).is_none() && third.map.get(small).is_none());

    // The holder takes the slots of the small map, and the six slots end.
    // No key of the ended slots finds a value, also not a key of the first
    // slot, and the key of the small map finds its value.
    third.map = std::move(second.map);
    CRUCIBLE_FATAL_INVARIANT(third.map.get(high).is_none() && third.map.remove(high).is_none());
    CRUCIBLE_FATAL_INVARIANT(third.map.get(reused).is_none() && third.map.get(removed).is_none());
    CRUCIBLE_FATAL_INVARIANT(third.map.remove(small).expect("the key is live") == 20 && third.map.is_empty());
    CRUCIBLE_FATAL_INVARIANT(third.map.get(small).is_none() && third.map.remove(small).is_none());
}

void test_refusals(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            auto map = mint_slot_map<int, HandleTag>(kAlloc, Capacity{2});
            static_cast<void>(map.insert(1).expect("the map has a free slot"));
            std::move(map).expect_empty("the map still holds one value");
        },
        ::foundation::core::TextView{"foundation: fatal: the map still holds one value"});
}

// ── The property test ──────────────────────────────────────────────────────

// The model of one slot.  A key of the slot is live when the slot holds a
// value and the key has the last generation that the slot gave.  A slot
// retires when a remove takes the value of the largest live generation: the
// largest word of the generation minus 2.
struct SlotModel {
    std::uint64_t generation = 0;
    std::uint64_t value = 0;
    bool is_live = false;
    bool is_retired = false;
    // The six bytes after the flags, named, so a model of 64 slots holds no
    // padding byte (PaddedListFits of foundation/core/Scalar.h).
    FixedArray<unsigned char, 6> pad_after_flags{};
};

// One step of the property of a SlotMap.  The choice picks the operation:
// an insert below 5, a remove below 8, a read below 10, and else a run of
// cycles.  A cycle inserts the value at the top of the stack of the free
// slots and removes it with its key, so a slot of a narrow generation
// retires in a short run.  The source picks the probe of a remove or a read:
// the forged word for 0, the recent key at the probe position for 8 or more,
// and else the key of the last insert.  An insert keeps its key at the kept
// position of the recent keys.
struct SlotStep {
    std::uint64_t value = 0;
    std::uint64_t forged = 0;
    std::uint64_t cycles = 0;
    std::uint32_t choice = 0;
    std::uint32_t source = 0;
    std::uint32_t probe_position = 0;
    std::uint32_t kept_position = 0;
};

// The step of each value of its fields.  A forged word has an index of at
// most 127 and a generation of at most 511, so it names a slot of the map in
// about half of the draws.
[[nodiscard]] SlotStep draw_slot_step(Draw& draw) noexcept {
    SlotStep step{};
    step.choice = draw.integer<std::uint32_t>(0, 10);
    step.source = draw.integer<std::uint32_t>(0, 15);
    step.forged = draw.word() & 0x000001FF0000007Full;
    step.probe_position = draw.integer<std::uint32_t>(0, 63);
    step.value = draw.word();
    step.kept_position = draw.integer<std::uint32_t>(0, 63);
    step.cycles = draw.integer<std::uint64_t>(1, 64);
    return step;
}

// The most steps of one run.  A run of 64 steps on average holds about six
// runs of cycles, so a slot of a narrow generation retires in many runs.
inline constexpr std::size_t kMaxSlotSteps = 128;

// The property: random inserts, removes and reads, with live keys, stale keys
// and forged words, against a model of the slots that knows nothing of the
// stack of the free slots.  Each key that insert gives has a generation above
// each earlier generation of its slot, so no two keys are equal.  A read finds
// a value exactly when the model holds it, admit gives a key for a word
// exactly when the model holds the word, the count agrees, the walk gives
// the live values in the order of the slots, and an insert gives Full exactly
// when each slot holds a value or retired.  A probe is a forged word, the key
// of the last insert, or a recent key, so the stack reuses its top slot often
// and the slots of a narrow generation retire.  A probe with a key of the map
// reads and removes with that key, which can be stale.  A probe with only a
// word reads and removes with the key that admit gave.  A run draws its
// steps first, so a failure shrinks to a short sequence.  The result is the
// count of the retired slots of all the runs.
template <class Generation, std::uint32_t Capacity>
[[nodiscard]] std::uint64_t expect_property(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan,
                                            ::foundation::core::TextView name, RunCount runs) {
    std::uint64_t retired_slots = 0;
    property(test, plan, name, runs, [&retired_slots](Draw& draw) noexcept {
        // The words of some recent keys, and at the start some forged words.
        // A position with the word of a key holds that key too.
        FixedArray<std::uint64_t, 64> recent{};
        for (Index<64> const position : recent.indices()) {
            std::uint64_t const word = draw.word();
            recent.set(position, word);
        }
        FixedList<SlotStep, kMaxSlotSteps> const steps =
            draw.list<kMaxSlotSteps>([](Draw& inner) noexcept { return draw_slot_step(inner); });
        auto map = mint_slot_map<std::uint64_t, HandleTag, Generation>(
            kAlloc, ::foundation::core::Quantity<unit::Element, std::uint32_t>{Capacity});
        using Key = typename decltype(map)::key_type;
        using Word = typename Key::word_type;
        using ::foundation::core::Option;
        FixedArray<SlotModel, Capacity> model{};
        FixedArray<Option<Key>, 64> recent_keys{};
        std::size_t live = 0;
        std::size_t retired = 0;
        std::uint64_t const largest = std::uint64_t{::foundation::core::max_of<Generation>} - 2;
        auto const model_holds = [&model](std::uint64_t word) noexcept {
            auto slot = Index<Capacity>::check(::foundation::core::wrapping_narrow<std::uint32_t>(word));
            if (slot.is_none()) return false;
            SlotModel const& entry = model.at(std::move(slot).expect("the index is below the capacity"));
            return entry.is_live && entry.generation == word >> 32;
        };
        std::uint64_t last_inserted = 0;
        Option<Key> last_key{};
        // Inserts the value of the step.  False when the map and the model
        // disagree.
        auto const insert_step = [&map, &model, &live, &retired, &recent, &recent_keys, &last_inserted,
                                  &last_key](SlotStep const& step) noexcept {
            auto inserted = map.insert(step.value);
            if (inserted.is_err() != (live + retired == Capacity)) return false;
            if (inserted.is_err()) return true;
            Key const key = std::move(inserted).expect("the insert gave a key");
            std::uint64_t const value = step.value;
            bool const is_fresh =
                model.update(Index<Capacity>::check(index_of(key)).expect("an index below the capacity"),
                             [key, value](SlotModel& entry) noexcept {
                                 bool const is_new = !entry.is_live && !entry.is_retired
                                                  && generation_of(key) > entry.generation
                                                  && (generation_of(key) & 1u) == 1u;
                                 entry = SlotModel{generation_of(key), value, true, false};
                                 return is_new;
                             });
            ++live;
            Index<64> const position = Index<64>::check(step.kept_position).expect("below 64");
            recent.set(position, key.word().raw());
            recent_keys.set(position, Option<Key>::some(key));
            last_inserted = key.word().raw();
            last_key = Option<Key>::some(key);
            return is_fresh;
        };
        // Removes with the key.  The model holds the key exactly when the
        // remove must give a value.  False when the map and the model
        // disagree.
        auto const remove_key = [&map, &model, &model_holds, &live, &retired, largest](Key const key) noexcept {
            bool const is_held = model_holds(key.word().raw());
            auto removed = map.remove(key);
            if (removed.is_some() != is_held) return false;
            if (!is_held) return true;
            return model.update(Index<Capacity>::check(index_of(key)).expect("an index below the capacity"),
                                [&removed, &live, &retired, largest](SlotModel& entry) noexcept {
                                    bool const is_same = std::move(removed).expect("the key is live") == entry.value;
                                    entry.is_live = false;
                                    --live;
                                    if (entry.generation == largest) {
                                        entry.is_retired = true;
                                        ++retired;
                                    }
                                    return is_same;
                                });
        };
        for (SlotStep const& step : steps) {
            std::uint64_t probe_word = last_inserted;
            Option<Key> typed = last_key;
            if (step.source == 0) {
                probe_word = step.forged;
                typed = Option<Key>{};
            } else if (step.source >= 8) {
                Index<64> const position = Index<64>::check(step.probe_position).expect("below 64");
                probe_word = recent.at(position);
                typed = recent_keys.at(position);
            }
            bool const is_held = model_holds(probe_word);
            Option<Key> const admitted = map.admit(Word{probe_word});
            if (admitted.is_some() != is_held) return false;
            Option<Key> probe = typed.is_some() ? typed : admitted;
            bool is_agreed = true;
            if (step.choice < 5) {
                is_agreed = insert_step(step);
            } else if (step.choice < 8) {
                is_agreed = std::move(probe).match([&remove_key](Key const key) noexcept { return remove_key(key); },
                                                   [] noexcept { return true; });
            } else if (step.choice < 10) {
                is_agreed = std::move(probe).match(
                    [&map, &model, is_held](Key const key) noexcept {
                        auto found = map.get(key);
                        if (found.is_some() != is_held) return false;
                        if (!is_held) return true;
                        std::uint64_t const held = *std::move(found).expect("the key is live");
                        return held == model.at(Index<Capacity>::check(index_of(key)).expect("below")).value;
                    },
                    [] noexcept { return true; });
            } else {
                for (std::uint64_t cycle = 0; cycle != step.cycles && is_agreed && live + retired != Capacity;
                     ++cycle) {
                    is_agreed = insert_step(step)
                             && Option<Key>{last_key}.match(
                                 [&remove_key](Key const key) noexcept { return remove_key(key); },
                                 [] noexcept { return false; });
                }
            }
            if (!is_agreed || map.size() != live || map.is_empty() != (live == 0)) return false;
            FixedList<Key, Capacity> keys{};
            map.for_each_key([&keys](Key const key) noexcept {
                static_cast<void>(keys.append(key).expect("the map holds at most Capacity values"));
            });
            FixedList<Key, Capacity> const& walked = keys;
            if (walked.size() != live) return false;
            std::uint32_t at = 0;
            for (Key const key : walked) {
                while (!model.at(Index<Capacity>::check(at).expect("below the capacity")).is_live) {
                    ++at;
                }
                std::uint64_t const expected = model.at(Index<Capacity>::check(at).expect("below the capacity")).value;
                if (index_of(key) != at || !model_holds(key.word().raw())) return false;
                if (*map.get(key).expect("the key is live") != expected) return false;
                ++at;
            }
        }
        retired_slots += retired;
        return true;
    });
    return retired_slots;
}

// The runs of each map: about 32768, 16384 and 8192 steps.  The two maps of
// a narrow generation retire slots, and the map of a wide one retires none.
void test_map_agrees_with_the_model(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    std::uint64_t const narrow_few = expect_property<std::uint8_t, 8>(
        test, plan, "a SlotMap of 8 slots and 8-bit generations agrees with its model", RunCount{512});
    std::uint64_t const narrow_many = expect_property<std::uint8_t, 64>(
        test, plan, "a SlotMap of 64 slots and 8-bit generations agrees with its model", RunCount{256});
    std::uint64_t const wide = expect_property<std::uint32_t, 16>(
        test, plan, "a SlotMap of 16 slots and 32-bit generations agrees with its model", RunCount{128});
    CRUCIBLE_FATAL_INVARIANT(narrow_few != 0 && narrow_many != 0 && wide == 0);
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    test_insert_get_remove();
    test_full_map();
    test_linear_values();
    test_insert_with_key();
    test_insert_with_key_of_a_linear_value();
    test_admitted_words();
    test_last_generation_retires_the_slot();
    test_each_key_has_a_live_generation();
    test_walk_in_slot_order();
    test_key_of_a_walk_after_the_remove_of_its_value(test);
    test_ref_survives_inserts();
    test_over_aligned_values();
    test_each_value_ends_once_in_slot_order();
    test_moves();
    test_member_map();
    test_member_mint_with_a_note(test);
    test_key_of_second_object_of_member_map();
    test_key_of_second_map_of_one_site();
    test_stale_key_of_ended_slots();
    test_keys_after_each_change_of_their_slots();
    test_refusals(test);
    test_map_agrees_with_the_model(test, plan);
    return 0;
}
