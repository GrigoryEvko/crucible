// Tests of foundation/core/Index.h and foundation/core/Array.h: the checked
// index, the loop of the indexes, and the FixedArray with its View, its
// proven reads and its compare.  The models of the check of an index and of
// the writes of a FixedArray run as properties of fixy/check/Property.h,
// which shrink a failure to a small input.

#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/List.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/effects/Effect.h>

#include "property_main.h"

#include <cstddef>
#include <cstdint>

#include <array>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::FixedArray;
using ::foundation::core::Index;
using ::foundation::core::index;
using ::foundation::core::IndexRange;
using ::foundation::core::View;

struct NoDefault {
    int value;
    explicit NoDefault(int from) noexcept : value{from} {}
    [[nodiscard]] friend bool operator==(NoDefault, NoDefault) noexcept = default;
};

// A linear end, for the bodies of the element door and the frame door.
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] LinearEnd {
    int handle = 0;
    constexpr explicit LinearEnd(int value) noexcept : handle{value} {}
    constexpr LinearEnd(LinearEnd&&) noexcept = default;
    constexpr LinearEnd& operator=(LinearEnd&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    LinearEnd(LinearEnd const&) = delete("a linear end of the test does not copy");
    LinearEnd& operator=(LinearEnd const&) = delete("a linear end of the test does not copy");
};

// The check of an index is a value exactly when the number is below the
// count.  A plain compare is the model.
void test_index_check_agrees_with_the_model(PropertyPlan const& plan) {
    property(kTest, plan, "the check of an index agrees with a compare", RunCount{4096}, [](Draw& draw) noexcept {
        std::size_t const raw = draw.integer<std::size_t>(0, 39);
        auto checked = Index<32>::check(raw);
        bool is_agreed = checked.is_some() == (raw < 32);
        for (Index<32> const position : checked) {
            is_agreed = is_agreed && position.raw() == raw;
        }
        return is_agreed;
    });
    CRUCIBLE_TEST_ASSERT(kTest, Index<1>::check(0).is_some());
    CRUCIBLE_TEST_ASSERT(kTest, Index<1>::check(1).is_none());
}

void test_index_range_visits_each_index_in_order() {
    std::size_t expected = 0;
    for (Index<6> const position : IndexRange<6>{}) {
        CRUCIBLE_TEST_ASSERT(kTest, position.raw() == expected);
        ++expected;
    }
    CRUCIBLE_TEST_ASSERT(kTest, expected == 6);
}

// A cursor of an IndexRange never makes an index past its range: a read at
// the end and a step past the end end the process in each build.  The End of
// the range gives no read, so the read takes a cursor at that End.  Each one
// runs in a child through expect_dies of the Check family.
void test_index_cursor_at_the_end_aborts(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            ::foundation::core::IndexCursor<3> const cursor{IndexRange<3>::end()};
            static_cast<void>((*cursor).raw());
        },
        ::fixy::TextView{"a read through the end cursor of an IndexRange"});
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            auto cursor = IndexRange<1>::begin();
            ++cursor;
            ++cursor;
        },
        ::fixy::TextView{"a step past the end cursor of an IndexRange"});
}

void test_fixed_array_starts_with_zeros() {
    FixedArray<std::uint64_t, 16> const words;
    for (std::uint64_t const word : words) {
        CRUCIBLE_TEST_ASSERT(kTest, word == 0);
    }
    CRUCIBLE_TEST_ASSERT(kTest, words.size() == 16);
}

// An element whose default constructor is not trivial: it starts with the
// value 7.
struct Seven {
    int value = 7;
};

// An array past the bound of the list constructor still value-initializes
// each element.  The array lives in static storage, because it holds 256 KB.
void test_large_fixed_array_value_initializes() {
    static FixedArray<Seven, 65536> sevens;
    static FixedArray<std::uint32_t, 65536> zeros;
    std::size_t sevens_seen = 0;
    for (Seven const& element : sevens) {
        if (element.value == 7) ++sevens_seen;
    }
    std::size_t zeros_seen = 0;
    for (std::uint32_t const element : zeros) {
        if (element == 0) ++zeros_seen;
    }
    CRUCIBLE_TEST_ASSERT(kTest, sevens_seen == 65536 && zeros_seen == 65536);
    sevens.set(index<65535>(), Seven{.value = 8});
    CRUCIBLE_TEST_ASSERT(kTest, sevens.at(Index<65536>::check(65535).expect("65535 is below 65536")).value == 8);
}

void test_fixed_array_reads_at_proven_indexes() {
    FixedArray<int, 4> numbers{4, 8, 15, 16};
    CRUCIBLE_TEST_ASSERT(kTest, numbers.at(index<0>()) == 4);
    CRUCIBLE_TEST_ASSERT(kTest, numbers.at(index<3>()) == 16);
    numbers.set(index<1>(), 9);
    int total = 0;
    for (Index<4> const position : numbers.indices()) {
        total += numbers.at(position);
    }
    CRUCIBLE_TEST_ASSERT(kTest, total == 4 + 9 + 15 + 16);
    // An index from data goes through its check, and a number past the end
    // gives no element.
    std::size_t const from_data = 2;
    for (Index<4> const position : Index<4>::check(from_data)) {
        CRUCIBLE_TEST_ASSERT(kTest, numbers.at(position) == 15);
    }
    CRUCIBLE_TEST_ASSERT(kTest, Index<4>::check(from_data + 2).is_none());
    // An index of a smaller count widens.
    Index<2> const small = index<1>();
    CRUCIBLE_TEST_ASSERT(kTest, numbers.at(small) == 9);
}

// The element door of a keyed holder writes one element in place and gives the
// result of its body.  A value read gives the element, and each other element
// keeps its value.
void test_fixed_array_element_door_writes_in_place() {
    auto words = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::uint64_t, 4>,
                                                FixedArray<std::uint64_t, 4>{1, 2, 4, 8});
    words.with_element(index<2>(), [](std::uint64_t& word) noexcept { word |= 16; });
    int const steps = words.with_element(index<0>(), [](std::uint64_t& word) noexcept {
        ++word;
        return 1;
    });
    std::uint64_t const third = words.read(index<2>());
    CRUCIBLE_TEST_ASSERT(kTest, steps == 1 && third == 20);
    FixedArray<std::uint64_t, 4> const expected{2, 2, 20, 8};
    bool const is_equal =
        words.with_view([&expected](auto run) noexcept { return ::foundation::core::equal(run, expected.view()); });
    CRUCIBLE_TEST_ASSERT(kTest, is_equal);
}

// The element door of an array with no key gives an element that a body reads,
// and an element that two threads can write at the same time.
void test_fixed_array_element_door_with_no_key() {
    FixedArray<std::uint64_t, 4> words{1, 2, 4, 8};
    std::uint64_t const third = words.with_element(index<2>(), [](std::uint64_t const& word) noexcept { return word; });
    FixedArray<::foundation::core::Atomic<std::uint64_t>, 2> counters;
    std::uint64_t const before =
        counters.with_element(index<1>(), [](::foundation::core::Atomic<std::uint64_t>& counter) noexcept {
            return counter.fetch_add_acq_rel(3);
        });
    CRUCIBLE_TEST_ASSERT(kTest, third == 4 && before == 0);
    CRUCIBLE_TEST_ASSERT(kTest,
                         counters.at(index<1>()).load_acquire() == 3 && counters.at(index<0>()).load_acquire() == 0);
}

// The element door with arguments gives the body the element and then each
// argument.  A linear value of the caller goes in by a reference that is not
// const, as the token of a door of a synchronized element does, and the
// caller ends it after the door.  The body writes a second argument, and the
// caller reads the change.
void test_fixed_array_element_door_takes_arguments() {
    FixedArray<::foundation::core::Atomic<std::uint64_t>, 2> counters;
    LinearEnd token{4};
    int seen = 0;
    std::uint64_t const before = counters.with_element(
        index<0>(),
        [](::foundation::core::Atomic<std::uint64_t>& counter, LinearEnd& proof, int& out) noexcept {
            out = proof.handle;
            return counter.fetch_add_acq_rel(1);
        },
        token, seen);
    CRUCIBLE_TEST_ASSERT(kTest, before == 0 && seen == 4 && counters.at(index<0>()).load_acquire() == 1);
    ::foundation::linear::drop(std::move(token));
}

// One element of the value door: a value and the count of the calls that
// built it.
struct Built {
    int value = 0;
    int calls = 0;
};

// The function of the value door for the test: it counts its calls through
// the reference argument.
[[nodiscard]] Built build_counted(int value, int& calls) noexcept {
    ++calls;
    return Built{.value = value, .calls = calls};
}

// The value door builds the element at its index from fn(args...), one call
// for each door, and each other element keeps its value.  A function and a
// lambda with no capture serve as fn, and a reference argument carries a
// count back to the caller.
void test_fixed_array_value_door_builds_in_place() {
    FixedArray<Built, 3> built{};
    int calls = 0;
    built.build_at(index<1>(), build_counted, 7, calls);
    built.build_at(
        Index<3>::check(2).expect("2 is below 3"),
        [](int value, int& count) noexcept { return Built{.value = value * 2, .calls = ++count}; }, 5, calls);
    CRUCIBLE_TEST_ASSERT(kTest, calls == 2);
    CRUCIBLE_TEST_ASSERT(kTest, built.at(index<0>()).value == 0 && built.at(index<0>()).calls == 0);
    CRUCIBLE_TEST_ASSERT(kTest, built.at(index<1>()).value == 7 && built.at(index<1>()).calls == 1);
    CRUCIBLE_TEST_ASSERT(kTest, built.at(index<2>()).value == 10 && built.at(index<2>()).calls == 2);
    built.build_at(index<1>(), build_counted, 3, calls);
    CRUCIBLE_TEST_ASSERT(kTest, built.at(index<1>()).value == 3 && built.at(index<1>()).calls == 3);

    // An array of one element, which GCC reads as an array of one byte at
    // the end of its class.
    FixedArray<Built, 1> one{};
    one.build_at(index<0>(), build_counted, 4, calls);
    CRUCIBLE_TEST_ASSERT(kTest, one.at(index<0>()).value == 4 && one.at(index<0>()).calls == 4);
}

// A static array whose function of the value door reads the element that the door
// builds, by the name of the array.
[[nodiscard]] FixedArray<Built, 2>& reached_built() noexcept {
    static FixedArray<Built, 2> built{};
    return built;
}

[[nodiscard]] Built build_after_a_read(int value) noexcept {
    Built made{.value = value, .calls = 0};
    made.calls = reached_built().at(index<0>()).value;
    return made;
}

// An element that its function builds beside the slot takes the slot after the
// function returned, so the function reads the old element.
void test_fixed_array_value_door_keeps_the_old_element_while_it_builds() {
    reached_built().build_at(index<0>(), build_after_a_read, 7);
    CRUCIBLE_TEST_ASSERT(kTest, reached_built().at(index<0>()).value == 7);
    CRUCIBLE_TEST_ASSERT(kTest, reached_built().at(index<0>()).calls == 0);
    reached_built().build_at(index<0>(), build_after_a_read, 9);
    CRUCIBLE_TEST_ASSERT(kTest, reached_built().at(index<0>()).value == 9);
    CRUCIBLE_TEST_ASSERT(kTest, reached_built().at(index<0>()).calls == 7);
}

// The value door takes a value of the element type, which is a copy and no
// element of the array, and a reference to an owner of a different array.
struct HeldNumbers {
    FixedArray<int, 2> numbers{};
};

[[nodiscard]] int read_other(HeldNumbers const& held, int offset) noexcept {
    return held.numbers.at(index<1>()) + offset;
}

void test_fixed_array_value_door_takes_a_value_of_the_element() {
    FixedArray<int, 3> numbers{1, 2, 3};
    numbers.build_at(index<0>(), [](int value) noexcept { return value * 10; }, int{numbers.at(index<2>())});
    numbers.build_at(index<1>(), [](int value) noexcept { return value + 1; }, 41);
    CRUCIBLE_TEST_ASSERT(kTest, (numbers == FixedArray<int, 3>{30, 42, 3}));
    HeldNumbers const held{.numbers = {5, 6}};
    FixedArray<long, 2> wide{};
    wide.build_at(index<0>(), [](HeldNumbers const& given) noexcept { return long{read_other(given, 1)}; }, held);
    CRUCIBLE_TEST_ASSERT(kTest, wide.at(index<0>()) == 7 && wide.at(index<1>()) == 0);
}

// An element of three words takes its slot while the function of the value
// door runs.  The function writes the first part of the new element before it
// reads its argument.
struct Wide {
    long first = 0;
    long second = 0;
    long third = 0;
};

[[nodiscard]] Wide shift_first(long const& first) noexcept { return Wide{.first = 0, .second = first, .third = first}; }

// An argument that names a part of the old element, directly or through a
// local reference, reaches the function as a copy that the door read before
// the new element took the slot.
void test_fixed_array_value_door_reads_a_part_of_the_old_element_first() {
    FixedArray<Wide, 2> wides{};
    wides.build_at(index<0>(), [](long seed) noexcept { return Wide{.first = seed, .second = 0, .third = 0}; }, 7L);
    wides.build_at(index<1>(), [](long seed) noexcept { return Wide{.first = seed, .second = 0, .third = 0}; }, 5L);
    wides.build_at(index<0>(), shift_first, wides.at(index<0>()).first);
    long const& first = wides.at(index<1>()).first;
    wides.build_at(index<1>(), shift_first, first);
    CRUCIBLE_TEST_ASSERT(kTest, wides.at(index<0>()).first == 0 && wides.at(index<0>()).second == 7);
    CRUCIBLE_TEST_ASSERT(kTest, wides.at(index<0>()).third == 7);
    CRUCIBLE_TEST_ASSERT(kTest, wides.at(index<1>()).first == 0 && wides.at(index<1>()).second == 5);
    CRUCIBLE_TEST_ASSERT(kTest, wides.at(index<1>()).third == 5);
}

[[nodiscard]] Wide shift_wide(Wide const& old) noexcept {
    return Wide{.first = 0, .second = old.first, .third = old.second};
}
[[nodiscard]] Built count_built(Built const& old) noexcept { return Built{.value = old.calls, .calls = old.value}; }

// An element of three words that names an object of a type that it holds no part of.
struct Named {
    long first = 0;
    long second = 0;
    ::foundation::core::Option<::foundation::core::Ref<Built const>> source{};
};

// The door copies only an argument of the type of the element or of a part of it.  So an element
// keeps a borrow of each other argument, and that borrow names the object of the caller.
void test_fixed_array_value_door_keeps_a_borrow_of_an_argument_of_the_caller() {
    FixedArray<Named, 2> names{};
    Built source{.value = 4, .calls = 1};
    names.build_at(
        index<0>(),
        [](Built const& given, long first) noexcept {
            return Named{.first = first,
                         .second = 0,
                         .source =
                             ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(given)))};
        },
        source, 9L);
    source.value = 5;
    CRUCIBLE_TEST_ASSERT(kTest, names.at(index<0>()).first == 9);
    CRUCIBLE_TEST_ASSERT(
        kTest, names.at(index<0>()).source.is_some_and([](::foundation::core::Ref<Built const> held) noexcept {
            return held->value == 5;
        }));
}

// A const reference to an element, of the same slot or of another one, is an
// argument of the value door.  The function reads the old element: an element
// built in its slot reads a copy that the door made first, and an element built
// beside its slot is read before the slot changes.
void test_fixed_array_value_door_takes_a_const_element() {
    FixedArray<Wide, 2> wides{};
    wides.build_at(index<0>(), [](long seed) noexcept { return Wide{.first = seed, .second = 2, .third = 3}; }, 9L);
    wides.build_at(index<0>(), shift_wide, wides.at(index<0>()));
    CRUCIBLE_TEST_ASSERT(kTest, wides.at(index<0>()).first == 0 && wides.at(index<0>()).second == 9);
    CRUCIBLE_TEST_ASSERT(kTest, wides.at(index<0>()).third == 2);
    Wide const& other = wides.at(index<0>());
    wides.build_at(index<1>(), shift_wide, other);
    CRUCIBLE_TEST_ASSERT(kTest, wides.at(index<1>()).first == 0 && wides.at(index<1>()).second == 0);
    CRUCIBLE_TEST_ASSERT(kTest, wides.at(index<1>()).third == 9);

    FixedArray<Built, 2> built{Built{.value = 1, .calls = 2}, Built{.value = 5, .calls = 6}};
    built.build_at(index<0>(), count_built, built.at(index<0>()));
    built.build_at(index<1>(), count_built, built.at(index<0>()));
    CRUCIBLE_TEST_ASSERT(kTest, built.at(index<0>()).value == 2 && built.at(index<0>()).calls == 1);
    CRUCIBLE_TEST_ASSERT(kTest, built.at(index<1>()).value == 1 && built.at(index<1>()).calls == 2);
}

// set writes one element, and exchange writes one element and gives back the
// value that it held.  Each other element keeps its value.  An element that
// only moves, such as a HeapArray, takes the two doors.
void test_fixed_array_value_doors_write_one_element() {
    FixedArray<int, 4> numbers{1, 2, 3, 4};
    numbers.set(index<1>(), 20);
    int const seven = 7;
    numbers.set(Index<4>::check(3).expect("3 is below 4"), seven);
    int const held = numbers.exchange(index<0>(), 10);
    CRUCIBLE_TEST_ASSERT(kTest, held == 1 && (numbers == FixedArray<int, 4>{10, 20, 3, 7}));
    numbers.set(index<2>(), numbers.at(index<0>()));
    CRUCIBLE_TEST_ASSERT(kTest, (numbers == FixedArray<int, 4>{10, 20, 10, 7}));

    auto const alloc = ::foundation::effects::testing::test().alloc;
    FixedArray<::foundation::core::HeapArray<int>, 2> runs{};
    runs.set(index<1>(),
             ::foundation::core::mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<3>(), 5));
    ::foundation::core::HeapArray<int> const taken = runs.exchange(
        index<1>(), ::foundation::core::mint_heap_array(alloc, ::foundation::core::HeapCount<int>::constant<1>(), 6));
    CRUCIBLE_TEST_ASSERT(kTest,
                         taken.size() == 3 && runs.at(index<1>()).size() == 1 && runs.at(index<0>()).size() == 0);
}

// An element that counts its steps and has no assignment, as an element with
// a Monotonic part.
struct Stepped {
    std::uint32_t steps = 0;
    std::uint32_t last = 0;
    constexpr Stepped() noexcept = default;
    constexpr Stepped(Stepped const&) noexcept = default;
    Stepped& operator=(Stepped const&) = delete("an element of the test moves only by its own steps");
    constexpr void step(std::uint32_t value) noexcept {
        ++steps;
        last = value;
    }
};

// update gives the body a copy of the element and puts the copy back.  It
// gives the result of the body, each other element keeps its value, and an
// element with no assignment takes the door too.
void test_fixed_array_update_changes_one_element() {
    FixedArray<int, 4> numbers{1, 2, 3, 4};
    int const doubled = numbers.update(index<1>(), [](int& number) noexcept {
        number += 18;
        return number * 2;
    });
    CRUCIBLE_TEST_ASSERT(kTest, doubled == 40 && (numbers == FixedArray<int, 4>{1, 20, 3, 4}));

    FixedArray<Stepped, 3> counts{};
    for (std::uint32_t value = 1; value <= 4; ++value) {
        counts.update(index<2>(), [value](Stepped& count) noexcept { count.step(value); });
    }
    CRUCIBLE_TEST_ASSERT(kTest, counts.at(index<2>()).steps == 4 && counts.at(index<2>()).last == 4);
    CRUCIBLE_TEST_ASSERT(kTest, counts.at(index<0>()).steps == 0 && counts.at(index<1>()).steps == 0);

    // While a body runs, the array holds whole elements, so a read of each
    // element through the name of the array gives the value before the call.
    FixedArray<int, 2> pair{5, 6};
    int const seen = pair.update(index<0>(), [&read = ::fixy::as_const(pair)](int& number) noexcept {
        number = 50;
        return read.at(index<0>()) + read.at(index<1>());
    });
    CRUCIBLE_TEST_ASSERT(kTest, seen == 11 && (pair == FixedArray<int, 2>{50, 6}));
}

// An element whose copy is not trivial, so the test oracle of update does not
// compare its bytes.
struct Noted {
    int value = 0;
    constexpr Noted() noexcept = default;
    constexpr Noted(Noted const& other) noexcept : value{other.value} {}
    constexpr Noted& operator=(Noted const& other) noexcept {
        value = other.value;
        return *this;
    }
};

void add_ten(FixedArray<Noted, 2>& array, Index<2> at) noexcept {
    array.update(at, [](Noted& element) noexcept { element.value += 10; });
}
void add_ten(FixedArray<int, 2>& array, Index<2> at) noexcept {
    array.update(at, [](int& element) noexcept { element += 10; });
}

// The arrays of the nested updates.  The arm gate of update refuses a body
// that captures a writer of the array, so a body reaches its array through a
// static.  Each array takes one use in a process.
[[nodiscard]] FixedArray<Noted, 2>& static_noted() noexcept {
    static FixedArray<Noted, 2> noted{};
    return noted;
}

[[nodiscard]] FixedArray<int, 2>& static_numbers() noexcept {
    static FixedArray<int, 2> numbers{};
    return numbers;
}

// A nested update of the same element, through a helper that no gate sees,
// loses its step: the outer door puts back its own copy.  A nested update of
// another element keeps its step.  A build with the test oracles ends the
// process on a lost step of a trivially copyable element.
void test_fixed_array_update_loses_a_nested_step(::fixy::TestRunnerCtx const& test) {
    static_noted().update(index<0>(), [](Noted& element) noexcept {
        add_ten(static_noted(), index<0>());
        add_ten(static_noted(), index<1>());
        element.value += 1;
    });
    CRUCIBLE_TEST_ASSERT(test, static_noted().at(index<0>()).value == 1 && static_noted().at(index<1>()).value == 10);

    auto const lose_a_step = [] noexcept {
        static_numbers().update(index<0>(), [](int& element) noexcept {
            add_ten(static_numbers(), index<0>());
            element += 1;
        });
        return static_numbers().at(index<0>());
    };
    if constexpr (::foundation::has_test_oracles) {
        ::fixy::check::expect_dies(
            test, [&lose_a_step] noexcept { static_cast<void>(lose_a_step()); },
            ::fixy::TextView{"a body of update wrote the element that the door then puts back"});
    } else {
        CRUCIBLE_TEST_ASSERT(test, lose_a_step() == 1);
    }
}

// The identities that ended, and what the end of an element found in the
// watched array.
constexpr std::size_t kIdentities = 16;
constinit FixedArray<bool, kIdentities> ended_identities{};
constinit std::size_t next_identity = 0;
constinit bool is_watching = false;
constinit bool is_ended_element_seen = false;
constinit std::size_t reads_of_the_array = 0;

// An element with an assignment.  Each element that a copy or an assignment
// writes has an identity of its own.  The end of an element marks its identity
// and reads the watched array.
class Watched final {
public:
    constexpr Watched() noexcept = default;
    Watched(Watched const& /*other*/) noexcept : place_{next_identity} { ++next_identity; }
    Watched& operator=(Watched const& /*other*/) noexcept {
        end_();
        place_ = next_identity;
        ++next_identity;
        return *this;
    }
    ~Watched();

    [[nodiscard]] bool is_ended() const noexcept {
        return Index<kIdentities>::check(place_).is_some_and(
            [](Index<kIdentities> const& place) noexcept { return ended_identities.at(place); });
    }

private:
    void end_() const noexcept {
        Index<kIdentities>::check(place_).match(
            [](Index<kIdentities> place) noexcept { ended_identities.set(place, true); }, []() noexcept {});
    }

    std::size_t place_ = kIdentities;
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[order-owner-element](loan-key-static): an oracle of the order of an owner: its element reaches it through a static")
constinit FixedArray<Watched, 3> watched_array{};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

Watched::~Watched() {
    end_();
    if (!is_watching) return;
    ++reads_of_the_array;
    for (Watched const& element : watched_array)
        is_ended_element_seen = is_ended_element_seen || element.is_ended();
}

// The copy of update ends after its assignment to the element of the slot.  So
// the end of an element that reads the array finds a live element in each slot.
void test_the_end_of_the_copy_of_update_finds_a_whole_array() {
    for (Index<3> const slot : watched_array.indices())
        watched_array.set(slot, Watched{});
    is_watching = true;
    watched_array.update(index<1>(), [](Watched& element) noexcept { static_cast<void>(element.is_ended()); });
    is_watching = false;
    CRUCIBLE_TEST_ASSERT(kTest, reads_of_the_array == 1 && !is_ended_element_seen);
}

// The value doors of the run: fill writes each element, copy_from the N
// elements of a View, and copy_window a part that fits.  A window that does
// not fit writes nothing.
void test_fixed_array_value_doors_write_the_run() {
    FixedArray<std::uint32_t, 8> target;
    FixedArray<std::uint32_t, 8> const source{1, 2, 3, 4, 5, 6, 7, 8};
    target.fill(0xAB);
    CRUCIBLE_TEST_ASSERT(
        kTest, target.view().walk().all_of([](std::uint32_t const& value) noexcept { return value == 0xAB; }));
    target.copy_from(source.view());
    CRUCIBLE_TEST_ASSERT(kTest, target == source);

    View<std::uint32_t const> const two = source.view().window(0, 2).expect("two elements fit");
    CRUCIBLE_TEST_ASSERT(kTest, target.copy_window(6, two).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, (target == FixedArray<std::uint32_t, 8>{1, 2, 3, 4, 5, 6, 1, 2}));
    CRUCIBLE_TEST_ASSERT(kTest, target.copy_window(7, two).is_err());
    CRUCIBLE_TEST_ASSERT(kTest, target.copy_window(9, View<std::uint32_t const>{}).is_err());
    CRUCIBLE_TEST_ASSERT(kTest, target.copy_window(8, View<std::uint32_t const>{}).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, (target == FixedArray<std::uint32_t, 8>{1, 2, 3, 4, 5, 6, 1, 2}));
}

// A copy from a View of the same array gives the array the values that the
// View held before the copy, for each direction of the overlap.
void test_fixed_array_copy_doors_take_their_own_run() {
    FixedArray<std::uint32_t, 8> up{1, 2, 3, 4, 5, 6, 7, 8};
    CRUCIBLE_TEST_ASSERT(kTest, up.copy_window(2, up.view().window(0, 6).expect("six elements fit")).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, (up == FixedArray<std::uint32_t, 8>{1, 2, 1, 2, 3, 4, 5, 6}));
    FixedArray<std::uint32_t, 8> down{1, 2, 3, 4, 5, 6, 7, 8};
    CRUCIBLE_TEST_ASSERT(kTest, down.copy_window(0, down.view().window(2, 6).expect("six elements fit")).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, (down == FixedArray<std::uint32_t, 8>{3, 4, 5, 6, 7, 8, 7, 8}));
    down.copy_from(down.view());
    CRUCIBLE_TEST_ASSERT(kTest, (down == FixedArray<std::uint32_t, 8>{3, 4, 5, 6, 7, 8, 7, 8}));
}

// The build door gives the array that its body wrote, alone for a body that
// gives void, and after the result for each other body.  Each element that
// the body does not write keeps its value initialization.  A constant
// evaluation takes the door too.
void test_build_fixed_array_gives_a_new_array() {
    FixedArray<int, 4> const squares = ::foundation::core::build_fixed_array<int, 4>([](auto run) noexcept {
        int next = 0;
        for (int& element : run) {
            element = next * next;
            ++next;
        }
    });
    CRUCIBLE_TEST_ASSERT(kTest, (squares == FixedArray<int, 4>{0, 1, 4, 9}));

    FixedArray<std::uint32_t, 2> const words{5, 6};
    auto [count, head] = ::foundation::core::build_fixed_array<std::uint32_t, 3>([&words](auto run) noexcept {
        ::foundation::core::copy(::foundation::core::take_window<2>(std::move(run), 0).expect("two elements fit"),
                                 words.view());
        return words.size();
    });
    CRUCIBLE_TEST_ASSERT(kTest, count == 2 && (head == FixedArray<std::uint32_t, 3>{5, 6, 0}));

    // A body that writes another array of the same type through a capture
    // by value of its View reads it, and the two frames have two brands.
    FixedArray<std::uint32_t, 3> const doubled =
        ::foundation::core::build_fixed_array<std::uint32_t, 3>([from = head.view()](auto run) noexcept {
            for (Index<3> const at : from.indices()) {
                auto element = run.get_mut(at.raw()).expect("an index of the View is an index of the run");
                *element = from.at(at) * 2;
            }
        });
    CRUCIBLE_TEST_ASSERT(kTest, (doubled == FixedArray<std::uint32_t, 3>{10, 12, 0}));
    static constexpr FixedArray<int, 2> threes = ::foundation::core::build_fixed_array<int, 2>([](auto run) noexcept {
        for (int& element : run)
            element = 3;
    });
    static_assert(threes.at(index<1>()) == 3);
}

// A body of the element door and of the frame door reads a linear local of
// the caller through a capture by const reference, and a body of the frame
// door of a list of linear ends takes the ends as its parameter.  The linear
// values stay with the caller, and the caller ends them after the doors.
void test_doors_take_a_body_that_borrows_a_linear_value() {
    LinearEnd end{5};
    LinearEnd const& reader = end;
    auto counts = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 2>);
    counts.with_element(index<0>(), [&reader](int& count) noexcept { count = reader.handle; });
    int const size =
        counts.with_mut([&reader](auto run) noexcept { return static_cast<int>(run.size()) + reader.handle; });
    ::foundation::core::FixedList<LinearEnd, 1> ends;
    static_cast<void>(ends.append(LinearEnd{2}).expect("the list has room"));
    auto [first, back] = with_mut(std::move(ends), [](auto run) noexcept { return run.size() == 1 ? 1 : 0; });
    CRUCIBLE_TEST_ASSERT(kTest, size == 7 && first == 1 && counts.read(index<0>()) == 5);
    LinearEnd taken = back.take_last().expect("the list holds one end");
    CRUCIBLE_TEST_ASSERT(kTest, taken.handle == 2);
    ::foundation::linear::drop(std::move(taken));
    std::move(back).expect_empty("the test took the end out of the list");
    ::foundation::linear::drop(std::move(end));
}

void test_fixed_array_view_fill_and_copy() {
    auto target = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::uint32_t, 8>);
    FixedArray<std::uint32_t, 8> const source{1, 2, 3, 4, 5, 6, 7, 8};
    target.with_mut([](auto run) noexcept { ::foundation::core::fill(std::move(run), std::uint32_t{0xAB}); });
    for (Index<8> const position : target.indices()) {
        CRUCIBLE_TEST_ASSERT(kTest, target.read(position) == 0xAB);
    }
    target.with_mut([&source](auto run) noexcept { ::foundation::core::copy(std::move(run), source.view()); });
    // The read door lends the View of the elements.
    target.with_view([&source](auto elements) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::equal(elements, source.view()));
        CRUCIBLE_TEST_ASSERT(kTest, elements.at(index<7>()) == 8);
        std::uint32_t sum = 0;
        for (Index<8> const position : elements.indices()) {
            sum += elements.at(position);
        }
        CRUCIBLE_TEST_ASSERT(kTest, sum == 36);
    });
    // A window of the run of a frame writes the elements of the array.
    target.with_mut([](auto run) noexcept {
        ::foundation::core::fill(::foundation::core::take_window(std::move(run), 2, 3).expect("three elements fit"),
                                 std::uint32_t{0});
    });
    CRUCIBLE_TEST_ASSERT(kTest,
                         target.read(index<1>()) == 2 && target.read(index<2>()) == 0 && target.read(index<4>()) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, target.read(index<5>()) == 6);
    bool const is_equal = target.with_view(
        [&source](auto elements) noexcept { return ::foundation::core::equal(elements, source.view()); });
    CRUCIBLE_TEST_ASSERT(kTest, !is_equal);
}

// window_at gives the window at a constant offset of a View of a fixed
// extent, and take_window_at gives the same window of a ViewMut, each with no
// Option.  The fixture neg_core_view_window_at_past_extent refuses a window
// past the extent.
void test_window_at_gives_a_constant_window() {
    FixedArray<int, 5> const values{1, 2, 3, 4, 5};
    auto const middle = values.view().template window_at<1, 3>();
    static_assert(decltype(middle)::extent == 3);
    CRUCIBLE_TEST_ASSERT(kTest, middle.at(index<0>()) == 2 && middle.at(index<2>()) == 4);
    FixedArray<int, 4> const written = ::foundation::core::build_fixed_array<int, 4>([](auto run) noexcept {
        ::foundation::core::fill(::foundation::core::take_window_at<2, 2>(std::move(run)), 7);
    });
    CRUCIBLE_TEST_ASSERT(kTest, (written == FixedArray<int, 4>{0, 0, 7, 7}));
}

// prefix_up_to gives the first count elements of a View, or each element for
// a count past the size: the window that a read door filled.
// take_prefix_up_to gives the same part of the run of a frame as a ViewMut,
// and a write through it writes the elements of the array.
void test_prefix_up_to_is_total() {
    auto numbers = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::uint32_t, 6>,
                                                  FixedArray<std::uint32_t, 6>{1, 2, 3, 4, 5, 6});
    std::size_t volatile seed = 4;
    std::size_t const filled = seed;
    numbers.with_view([filled](auto run) noexcept {
        View<std::uint32_t const> const elements{run};
        CRUCIBLE_TEST_ASSERT(kTest, elements.prefix_up_to(filled).size() == 4);
        CRUCIBLE_TEST_ASSERT(kTest, elements.prefix_up_to(filled * 10).size() == 6);
        CRUCIBLE_TEST_ASSERT(kTest, elements.prefix_up_to(0).size() == 0);
    });
    std::size_t const taken = numbers.with_mut([filled](auto run) noexcept {
        auto prefix = ::foundation::core::take_prefix_up_to(std::move(run), filled);
        std::size_t const count = prefix.size();
        ::foundation::core::fill(std::move(prefix), std::uint32_t{0});
        return count;
    });
    CRUCIBLE_TEST_ASSERT(kTest, taken == 4);
    CRUCIBLE_TEST_ASSERT(kTest, numbers.read(index<3>()) == 0 && numbers.read(index<4>()) == 5);
    std::size_t const whole = numbers.with_mut(
        [](auto run) noexcept { return ::foundation::core::take_prefix_up_to(std::move(run), 1000).size(); });
    CRUCIBLE_TEST_ASSERT(kTest, whole == 6);
}

// erase_brand gives the writer of the same run and extent on the erased
// identity, and a write through it writes the elements of the array.  The
// runs of two frames of one element type and extent give one erased type.
void test_erase_brand_keeps_the_run() {
    auto first = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::uint32_t, 4>,
                                                FixedArray<std::uint32_t, 4>{1, 2, 3, 4});
    auto second = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::uint32_t, 4>,
                                                 FixedArray<std::uint32_t, 4>{5, 6, 7, 8});
    first.with_mut([&second](auto first_run) noexcept {
        second.with_mut([&first_run](auto second_run) noexcept {
            auto erased_first = ::foundation::core::erase_brand(std::move(first_run));
            auto erased_second = ::foundation::core::erase_brand(std::move(second_run));
            static_assert(std::is_same_v<decltype(erased_first), decltype(erased_second)>);
            static_assert(decltype(erased_first)::extent == 4);
            static_assert(!::foundation::brand::IsFreshBrand<typename decltype(erased_first)::brand_type>);
            CRUCIBLE_TEST_ASSERT(kTest, erased_first.size() == 4 && erased_second.size() == 4);
            ::foundation::core::copy(std::move(erased_first), erased_second.view());
        });
    });
    CRUCIBLE_TEST_ASSERT(kTest, first.read(index<0>()) == 5 && first.read(index<3>()) == 8);
    CRUCIBLE_TEST_ASSERT(kTest, second.read(index<0>()) == 5);
}

// get gives a Ref of the element below the count, and no value at or past the
// count, for the View and the ViewMut of the frame of a holder, for the View
// of its read door, and for a FixedArray.  The holder keeps the writes of each
// frame.
void test_get_reads_below_the_count_in_a_holder() {
    auto numbers =
        ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>, FixedArray<int, 4>{4, 8, 15, 16});
    numbers.with_mut([](auto run) noexcept {
        View<int const> const elements = run.view();
        CRUCIBLE_TEST_ASSERT(kTest, *elements.get(2).expect("the position is below the count") == 15);
        CRUCIBLE_TEST_ASSERT(kTest, elements.get(4).is_none());
        CRUCIBLE_TEST_ASSERT(kTest, elements.get(~std::size_t{0}).is_none());
        auto first = run.get_mut(0).expect("the position is below the count");
        *first = 5;
    });
    CRUCIBLE_TEST_ASSERT(kTest, numbers.read(index<0>()) == 5);

    numbers.with_view([](View<int const, 4> fixed_view) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, *fixed_view.get(3).expect("the position is below the count") == 16);
        CRUCIBLE_TEST_ASSERT(kTest, fixed_view.get(4).is_none());
    });

    numbers.with_mut([](auto run) noexcept {
        auto second = run.get_mut(1).expect("the position is below the count");
        *second = 9;
    });
    CRUCIBLE_TEST_ASSERT(kTest, numbers.read(index<1>()) == 9 && numbers.read(std::size_t{4}).is_none());

    // A Ref from get of a FixedArray reaches the element of the array.  Each
    // call of get has a fresh brand, and same_object accepts two brands.
    FixedArray<int, 4> const plain{4, 8, 15, 16};
    CRUCIBLE_TEST_ASSERT(kTest, *plain.get(1).expect("the position is below the count") == 8);
    CRUCIBLE_TEST_ASSERT(kTest, plain.get(4).is_none());
    auto const third = plain.get(2).expect("the position is below the count");
    CRUCIBLE_TEST_ASSERT(
        kTest, ::foundation::core::same_object(third, plain.get(2).expect("the position is below the count")));
}

void test_fixed_array_of_a_type_with_no_default() {
    FixedArray<NoDefault, 3> const values{NoDefault{1}, NoDefault{2}, NoDefault{3}};
    int total = 0;
    for (NoDefault const& value : values) {
        total += value.value;
    }
    CRUCIBLE_TEST_ASSERT(kTest, total == 6);
    FixedArray<NoDefault, 3> const same{NoDefault{1}, NoDefault{2}, NoDefault{3}};
    CRUCIBLE_TEST_ASSERT(kTest, values == same);
}

// The sum of the elements of an array, for a constant evaluation.
constexpr std::uint32_t sum_of(FixedArray<std::uint32_t, 4> const& values) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t const value : values) {
        sum += value;
    }
    return sum;
}

// The View of a FixedArray comes from a reference to its array, with no
// compare with a null pointer.  The build sets -fno-delete-null-pointer-checks,
// and with it GCC 16 does not fold the compare of the address of a
// block-scope static object with a null pointer in a constant evaluation.  A
// loop over a static FixedArray is then a constant expression only when the
// View has no such compare.
void test_fixed_array_view_of_a_static_is_constant() {
    static constexpr FixedArray<std::uint32_t, 4> values{1, 2, 3, 4};
    static constexpr std::uint32_t sum = sum_of(values);
    static_assert(sum == 10);
    CRUCIBLE_TEST_ASSERT(kTest, sum_of(values) == 10);
}

// One write of a run of writes: a position that is past the count in one
// write of five, and a value.
struct Write {
    std::size_t raw = 0;
    std::uint64_t value = 0;
};

// The most writes of one run, and the count of the runs: about 8192 writes,
// at 64 writes in a run on average.
inline constexpr std::size_t kMaxWrites = 128;
inline constexpr std::uint64_t kWriteRuns = 128;

// The property: random writes at checked indexes through the keyed element
// door give the elements of the same writes into a std::array.
void test_fixed_array_agrees_with_std_array(PropertyPlan const& plan) {
    property(kTest, plan, "the writes of a FixedArray agree with std::array", RunCount{kWriteRuns},
             [](Draw& draw) noexcept {
                 ::foundation::core::FixedList<Write, kMaxWrites> const writes =
                     draw.list<kMaxWrites>([](Draw& inner) noexcept {
                         std::size_t const raw = inner.integer<std::size_t>(0, 79);
                         return Write{raw, inner.word()};
                     });
                 auto array = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::uint64_t, 64>);
                 CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[std-array-model]: std::array is the model of the writes of a FixedArray")
                 std::array<std::uint64_t, 64> model{};
                 for (Write const& write : writes) {
                     for (Index<64> const position : Index<64>::check(write.raw)) {
                         std::uint64_t const value = write.value;
                         array.with_element(position, [value](std::uint64_t& element) noexcept { element = value; });
                     }
                     if (write.raw < model.size()) model[write.raw] = write.value;
                 }
                 bool is_agreed = true;
                 std::size_t position = 0;
                 for (Index<64> const index : array.indices()) {
                     is_agreed = is_agreed && array.read(index) == model[position];
                     ++position;
                 }
                 CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
                 return is_agreed;
             });
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    test_index_check_agrees_with_the_model(plan);
    test_index_range_visits_each_index_in_order();
    test_index_cursor_at_the_end_aborts(test);
    test_fixed_array_starts_with_zeros();
    test_large_fixed_array_value_initializes();
    test_fixed_array_reads_at_proven_indexes();
    test_fixed_array_element_door_writes_in_place();
    test_fixed_array_element_door_with_no_key();
    test_fixed_array_element_door_takes_arguments();
    test_fixed_array_value_door_builds_in_place();
    test_fixed_array_value_door_keeps_the_old_element_while_it_builds();
    test_fixed_array_value_door_takes_a_value_of_the_element();
    test_fixed_array_value_door_reads_a_part_of_the_old_element_first();
    test_fixed_array_value_door_keeps_a_borrow_of_an_argument_of_the_caller();
    test_fixed_array_value_door_takes_a_const_element();
    test_fixed_array_value_doors_write_one_element();
    test_fixed_array_update_changes_one_element();
    test_fixed_array_update_loses_a_nested_step(test);
    test_the_end_of_the_copy_of_update_finds_a_whole_array();
    test_fixed_array_value_doors_write_the_run();
    test_fixed_array_copy_doors_take_their_own_run();
    test_build_fixed_array_gives_a_new_array();
    test_doors_take_a_body_that_borrows_a_linear_value();
    test_fixed_array_view_fill_and_copy();
    test_window_at_gives_a_constant_window();
    test_prefix_up_to_is_total();
    test_erase_brand_keeps_the_run();
    test_get_reads_below_the_count_in_a_holder();
    test_fixed_array_of_a_type_with_no_default();
    test_fixed_array_view_of_a_static_is_constant();
    test_fixed_array_agrees_with_std_array(plan);
    ::fixy::check::pass(kTest, "test_core_array: all tests passed\n");
    return 0;
}
